#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {

namespace {

// 模板中心初值；超出 raw 主门的候选再用模板椭圆内墨迹质心修正（附着符尾/连音弧会让峰值偏移
// 1–3px）。
void locate_measured_center(const CandidateContext& context, const HeadTemplate& head_template,
                            const cv::Rect& patch_rect, HeadObservation& observation,
                            bool extended) {
    observation.measured_width = head_template.image.cols;
    observation.measured_height = head_template.image.rows;
    observation.measured_cx = static_cast<double>(patch_rect.x) + head_template.image.cols / 2.0;
    observation.measured_cy = static_cast<double>(patch_rect.y) + head_template.image.rows / 2.0;
    if (!extended) {
        return;
    }
    const HeadFrame& frame = head_template.frame;
    const double a_px =
        std::max(1.0, static_cast<double>(std::lround(0.5 * frame.width_deg * context.deg)));
    const double b_px =
        std::max(1.0, static_cast<double>(std::lround(0.5 * frame.height_deg * context.deg)));
    const cv::Mat& ellipse =
        cached_ellipse_mask(context.masks, head_template.image.cols, head_template.image.rows,
                            head_template.image.cols / 2.0, head_template.image.rows / 2.0, a_px,
                            b_px, frame.angle_deg);
    const cv::Mat patch = context.binary(patch_rect);
    double sum_x = 0.0;
    double sum_y = 0.0;
    double count = 0.0;
    for (int py = 0; py < patch.rows; ++py) {
        const uint8_t* row = patch.ptr<uint8_t>(py);
        const uint8_t* mask_row = ellipse.ptr<uint8_t>(py);
        for (int px = 0; px < patch.cols; ++px) {
            if (row[px] != 0 && mask_row[px] != 0) {
                sum_x += px;
                sum_y += py;
                count += 1.0;
            }
        }
    }
    if (count >= 16.0) {
        observation.measured_cx = patch_rect.x + sum_x / count;
        observation.measured_cy = patch_rect.y + sum_y / count;
    }
}

// 已提前检出的 ♯/♭/♮ 字形框内不再出符头：♭ 的碗心也是“被墨围住的圆洞”，
// 形状与细空心头几乎一样（fixture night_dancer 实测），靠形状分不开；
// 但这些位置已经由 accidental_scan 占用，符头中心落进去必然是误检。
bool ring_position_allowed(const CandidateContext& context, const HeadObservation& observation) {
    if (context.ring_exemption == nullptr || context.ring_exemption->empty()) {
        return true;
    }
    const int mx = std::clamp(static_cast<int>(std::lround(observation.measured_cx)), 0,
                              context.ring_exemption->cols - 1);
    const int my = std::clamp(static_cast<int>(std::lround(observation.measured_cy)), 0,
                              context.ring_exemption->rows - 1);
    if (context.ring_exemption->at<uint8_t>(my, mx) != 0) {
        return false;
    }
    return true;
}

// Observation：一次性测出复核所需的全部量（不含接受/拒绝结论）；做决策只看 eval 表。
HeadObservation observe_candidate(const CandidateContext& context,
                                  const HeadTemplate& head_template, const cv::Rect& patch_rect,
                                  float score, const cv::Mat* ring_exemption_override,
                                  bool chord_member) {
    HeadObservation observation;
    observation.group = head_template.group;
    observation.hollow_family = head_template.hollow_family;
    observation.raw_ncc = score;
    observation.chord_member = chord_member;
    const double patch_cy = static_cast<double>(patch_rect.y) + patch_rect.height / 2.0;
    observation.off_staff_position =
        patch_cy < static_cast<double>(context.staff_lines.front()) - 0.75 * context.deg ||
        patch_cy > static_cast<double>(context.staff_lines.back()) + 0.75 * context.deg;
    if (!head_template.hollow_family) {
        observation.interior_ink =
            solid_interior_ink_ratio(context.binary, patch_rect, head_template, context.deg);
        observation.solid_shape_ok =
            solid_enough(context.binary, patch_rect, head_template.frame, context.deg);
    }
    const HeadCheckState checks = head_check_state(observation);
    locate_measured_center(context, head_template, patch_rect, observation,
                           checks.solid_extended || checks.hollow_extended);
    if (observation.hollow_family) {
        // 统计口径与旧实现一致：只有过族门/空心门的候选计入 hollow_checked；观察仍全量测量。
        if (context.stats != nullptr && (checks.raw_pass || checks.hollow_extended)) {
            ++context.stats->hollow_checked;
        }
        measure_hollow_geometry(context, head_template, patch_rect, observation);
    }
    RingSides sides;
    const cv::Mat* ring_exemption =
        ring_exemption_override != nullptr ? ring_exemption_override : context.ring_exemption;
    observation.ring_white_ratio = outer_ring_white_ratio(
        context.binary, context.line_mask, ring_exemption, observation.measured_cx,
        observation.measured_cy, observation.measured_width, observation.measured_height,
        head_template.frame.angle_deg, context.options.outer_ring_scale, &sides);
    observation.ring_side_min = std::min(sides.white[0], sides.white[1]);
    observation.ring_side_max = std::max(sides.white[0], sides.white[1]);
    observation.ring_position_ok = ring_position_allowed(context, observation);
    return observation;
}

// Evidence：只把保留规则（trace=true）的检查行写进 B6 decision trace；等 symbols 回填 accepted。
void emit_head_traces(const CandidateContext& context, const HeadTemplate& head_template,
                      const HeadDecision& decision, const cv::Rect& patch_rect) {
    if (context.trace == nullptr) {
        return;
    }
    const common::Rect box{patch_rect.x, patch_rect.y, patch_rect.width, patch_rect.height};
    const std::string_view target = target_name(head_template.group);
    for (const RuleCheck& check : decision.checks) {
        if (!check.trace) {
            continue;
        }
        context.trace->push_back(head_trace(check, target, context.cell, box));
    }
}

} // namespace

// 负形：四分休止是细折线，墨迹填不满其凸包；实心符头应接近实心。只看 frame 椭圆内墨迹：
// 谱线/符干/连音弧穿过 patch 会拉长外接轮廓，使凸包实心度假性跌破门（BLSME patch 更大）。
// 无墨/低墨（无面积 >1 的轮廓）→ best_solidity=0 → 拒绝，不再默认放行。
bool solid_enough(const cv::Mat& binary, const cv::Rect& patch_rect, const HeadFrame& frame,
                  double deg) {
    const cv::Mat patch_bin = binary(patch_rect);
    cv::Mat mask = cv::Mat::zeros(patch_bin.size(), CV_8U);
    cv::ellipse(mask, cv::Point(patch_rect.width / 2, patch_rect.height / 2),
                cv::Size(std::max(1, static_cast<int>(std::lround(0.5 * frame.width_deg * deg))),
                         std::max(1, static_cast<int>(std::lround(0.5 * frame.height_deg * deg)))),
                frame.angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED);
    cv::Mat inside;
    cv::bitwise_and(patch_bin, mask, inside);
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(inside, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    double best_solidity = 0.0;
    for (const auto& contour : contours) {
        const double area = cv::contourArea(contour);
        if (area <= 1.0) {
            continue;
        }
        std::vector<cv::Point> hull;
        cv::convexHull(contour, hull);
        const double hull_area = cv::contourArea(hull);
        if (hull_area > 1.0) {
            best_solidity = std::max(best_solidity, area / hull_area);
        }
    }
    return best_solidity >= 0.62;
}

std::string_view target_name(TemplateGroup group) {
    switch (group) {
    case TemplateGroup::kSolid:
        return "notehead.filled";
    case TemplateGroup::kHollowSmall:
        return "notehead.hollow_small";
    case TemplateGroup::kHollowLarge:
        return "notehead.hollow_large";
    }
    return "notehead";
}

bool verify_candidate(const CandidateContext& context, const std::vector<HeadTemplate>& templates,
                      TemplateGroup group, const cv::Rect& patch_rect, Hit* hit,
                      const cv::Mat* ring_exemption, HeadDecision* decision_out,
                      bool chord_member) {
    const std::size_t base = 2 * static_cast<std::size_t>(group);
    // 复核：中心 ±2px 内对 2 个原生尺寸 verifier 原型各 matchTemplate 一次，取 max 为
    // prototype_score（各原型绝对尺度不同，不能 resize 到同一 patch 再比）。
    const int cx = patch_rect.x + patch_rect.width / 2;
    const int cy = patch_rect.y + patch_rect.height / 2;
    int best_index = -1;
    double best_score = -1.0;
    cv::Rect best_patch;
    for (int index = 0; index < 2; ++index) {
        const HeadTemplate& prototype = templates[base + static_cast<std::size_t>(index)];
        const int width = prototype.image.cols;
        const int height = prototype.image.rows;
        const int x0 = std::clamp(cx - width / 2 - 2, 0, std::max(0, context.ink.cols - width));
        const int y0 = std::clamp(cy - height / 2 - 2, 0, std::max(0, context.ink.rows - height));
        const int x1 = std::min(context.ink.cols, x0 + width + 4);
        const int y1 = std::min(context.ink.rows, y0 + height + 4);
        if (x1 - x0 < width || y1 - y0 < height) {
            continue; // 贴裁片边放不下更大原型：跳过该原型（proposal 原型仍可放）
        }
        cv::Mat response;
        cv::matchTemplate(context.ink(cv::Rect(x0, y0, x1 - x0, y1 - y0)), prototype.image,
                          response, cv::TM_CCOEFF_NORMED);
        double score = 0.0;
        cv::Point location;
        cv::minMaxLoc(response, nullptr, &score, nullptr, &location);
        if (score > best_score) {
            best_index = index;
            best_score = score;
            best_patch = cv::Rect(x0 + location.x, y0 + location.y, width, height);
        }
    }
    if (best_index < 0) {
        return false;
    }
    const HeadTemplate& head_template = templates[base + static_cast<std::size_t>(best_index)];
    // 和弦重核：白环豁免了相邻已接受符头的墨，原型相关也按同一豁免重算（只算候选自己的
    // 可见墨）；raw 证据取整图与掩码两者的较大值。只对实心族且原 raw 低于实心内部墨入口门
    // (.58) 的候选启用：已过门（含 solid_interior 扩展）候选的 raw/confidence 不变，只有
    // 被邻头墨拖低、原本必拒的夹心候选才按自己的可见墨回到既有 raw 门槛（.58/.72 不变）。
    double raw_score = best_score;
    if (ring_exemption != nullptr && !ring_exemption->empty() && !head_template.hollow_family &&
        best_score < kSolidCheckNccMin) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const cv::Rect rect(best_patch.x + dx, best_patch.y + dy, best_patch.width,
                                    best_patch.height);
                if (rect.x < 0 || rect.y < 0 || rect.br().x > context.ink.cols ||
                    rect.br().y > context.ink.rows) {
                    continue;
                }
                raw_score = std::max(raw_score, masked_zncc(context.ink(rect), head_template.image,
                                                            (*ring_exemption)(rect)));
            }
        }
    }
    const HeadObservation observation =
        observe_candidate(context, head_template, best_patch, static_cast<float>(raw_score),
                          ring_exemption, chord_member);
    const HeadDecision decision = evaluate_head(observation, context.options);
    emit_head_traces(context, head_template, decision, best_patch);
    if (decision_out != nullptr) {
        *decision_out = decision;
    }
    if (!decision.accepted) {
        return false;
    }
    // 加权 ZNCC 只被 accepted 后的 placement / evidence 消费；拒绝的候选不必付 25 次代价。
    const double weighted_ncc =
        weighted_zncc_best(context.ink, head_template.image, head_template.weight,
                           context.line_mask, best_patch, kWzLineWeight);
    *hit = Hit{static_cast<float>(observation.measured_cx),
               static_cast<float>(observation.measured_cy),
               static_cast<float>(decision.hollow ? observation.coverage : observation.raw_ncc),
               static_cast<float>(observation.raw_ncc),
               head_template.frame.angle_deg,
               head_template.frame.width_deg,
               head_template.frame.height_deg,
               decision.hollow,
               decision.extended,
               observation.measured_width,
               observation.measured_height,
               static_cast<float>(weighted_ncc)};
    return true;
}

} // namespace aiaomr::measure::detail::headscan
