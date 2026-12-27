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
    // 观察只算决策/证据真正会读的量：实心 raw 已过主门（>=kSolidNccMin）时 interior 不进
    // trace 也不参与判定；raw<0.58 时 shape 只用于判断“能否被邻头豁免重核救回”，raw∈[0.58,
    // 0.72) 且 interior<0.85 时既不能过门也不会被重核救回（raw 不变），shape/ring 都不必算。
    // 这些量都不写 trace（decision.cpp 的 trace 标志只覆盖 family_ncc/interior/narrow/whole），
    // 被跳过时取默认值不会改变 accepted / trace 字节。
    bool need_ring = true;
    if (!head_template.hollow_family) {
        const bool raw_pass = observation.raw_ncc >= kSolidNccMin;
        if (!raw_pass) {
            observation.interior_ink =
                solid_interior_ink_ratio(context.binary, patch_rect, head_template, context.deg);
        }
        const bool extended_candidate = observation.raw_ncc >= kSolidCheckNccMin &&
                                        observation.interior_ink >= kSolidInteriorInkMin;
        need_ring = raw_pass || extended_candidate;
        // raw<0.58：shape_ok 决定重核是否可能（blocked 时直接判死）；raw>=0.58 且可过门/扩展时
        // 也要 shape。只有 raw∈[0.58,0.72) 且 interior<0.85 的必拒候选可以跳过。
        if (raw_pass || extended_candidate || observation.raw_ncc < kSolidCheckNccMin) {
            observation.solid_shape_ok =
                solid_enough(context.binary, patch_rect, head_template.frame, context.deg);
        }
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
    if (need_ring) {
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
    }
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
                      const cv::Mat* ring_exemption, HeadDecision* decision_out, bool chord_member,
                      RetryHint* retry_hint) {
    const std::size_t base = 2 * static_cast<std::size_t>(group);
    if (retry_hint != nullptr) {
        *retry_hint = RetryHint{};
    }
    // 复核：中心 ±2px 内对 2 个原生尺寸 verifier 原型各 matchTemplate 一次，取 max 为
    // prototype_score（各原型绝对尺度不同，不能 resize 到同一 patch 再比）。
    const int cx = patch_rect.x + patch_rect.width / 2;
    const int cy = patch_rect.y + patch_rect.height / 2;
    int best_index = -1;
    double best_score = -1.0;
    cv::Rect best_patch;
    cv::Mat response;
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
    // 空心候选族 raw<0.40 时无任何检查行进 trace、不可能接受/被重核救回（豁免不参与 raw）：
    // 直接判死，省掉空心几何测量与外圈白环扫描（决策与 trace 字节不变）。
    if (head_template.hollow_family && best_score < kHollowGeometryCheckNccMin) {
        return false;
    }
    if (retry_hint != nullptr) {
        // 之后所有失败重核调用（空心且 raw>=几何入口门）在 observe_candidate 里都会给
        // stats.hollow_checked +1；被剪掉的重核调用由 retry 循环补记。
        retry_hint->hollow_checked = head_template.hollow_family;
    }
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
        if (retry_hint != nullptr) {
            // 重核只可能经三条路翻盘：ring 门（和弦/邻头豁免）、实心 raw<0.58 由 masked_zncc
            // 抬高、和弦成员放宽侧白门。其余拒绝（shape/coverage/hole/whole/interior 不变）在
            // 后续轮次同样必拒，可永久跳过。hollow 的 tentative 也只在 rule_id=ring 时产生。
            bool possible = false;
            if (head_template.hollow_family) {
                possible = std::string_view(decision.rule_id) == "head.gate.ring";
            } else {
                possible = observation.solid_shape_ok &&
                           (best_score < kSolidCheckNccMin || observation.raw_ncc >= kSolidNccMin ||
                            observation.interior_ink >= kSolidInteriorInkMin);
            }
            retry_hint->possible = possible;
            if (possible) {
                const int cols = context.ink.cols;
                const int rows = context.ink.rows;
                int max_w = 0;
                int max_h = 0;
                for (const HeadTemplate& item : templates) {
                    max_w = std::max(
                        max_w,
                        item.hollow_family
                            ? std::max(3, static_cast<int>(std::lround(item.image.cols * 1.25)))
                            : item.image.cols);
                    max_h = std::max(
                        max_h,
                        item.hollow_family
                            ? std::max(3, static_cast<int>(std::lround(item.image.rows * 1.25)))
                            : item.image.rows);
                }
                int lo_x = patch_rect.x;
                int lo_y = patch_rect.y;
                int hi_x = patch_rect.br().x - 1;
                int hi_y = patch_rect.br().y - 1;
                const auto include = [&](int x0, int y0, int x1, int y1) {
                    lo_x = std::min(lo_x, x0);
                    lo_y = std::min(lo_y, y0);
                    hi_x = std::max(hi_x, x1);
                    hi_y = std::max(hi_y, y1);
                };
                const double ring_scale = context.options.outer_ring_scale;
                if (observation.measured_width >= 2.0 && observation.measured_height >= 2.0) {
                    const double rx = std::max(1.0, 0.5 * observation.measured_width * ring_scale);
                    const double ry = std::max(1.0, 0.5 * observation.measured_height * ring_scale);
                    include(std::clamp(static_cast<int>(std::floor(observation.measured_cx - rx)),
                                       0, cols - 1),
                            std::clamp(static_cast<int>(std::floor(observation.measured_cy - ry)),
                                       0, rows - 1),
                            std::clamp(static_cast<int>(std::ceil(observation.measured_cx + rx)), 0,
                                       cols - 1),
                            std::clamp(static_cast<int>(std::ceil(observation.measured_cy + ry)), 0,
                                       rows - 1));
                }
                // ring_position_allowed 读豁免图上的实测中心点。
                const int center_x =
                    std::clamp(static_cast<int>(std::lround(observation.measured_cx)), 0, cols - 1);
                const int center_y =
                    std::clamp(static_cast<int>(std::lround(observation.measured_cy)), 0, rows - 1);
                include(center_x, center_y, center_x, center_y);
                // chord_member_between / adjacent_to_accepted 读已接受头中心的窗口（中心像素在
                // 其椭圆内，故 occluder 掩码有像素）：x ±0.5·(patch.w+max_hit_w)，y
                // ±(patch.h+max_hit_h)。
                const double patch_cx = patch_rect.x + patch_rect.width / 2.0;
                const double patch_cy = patch_rect.y + patch_rect.height / 2.0;
                const double half_x = 0.5 * (patch_rect.width + max_w);
                const double half_y = patch_rect.height + max_h;
                include(std::clamp(static_cast<int>(std::floor(patch_cx - half_x)), 0, cols - 1),
                        std::clamp(static_cast<int>(std::floor(patch_cy - half_y)), 0, rows - 1),
                        std::clamp(static_cast<int>(std::ceil(patch_cx + half_x)), 0, cols - 1),
                        std::clamp(static_cast<int>(std::ceil(patch_cy + half_y)), 0, rows - 1));
                lo_x = std::clamp(lo_x, 0, cols - 1);
                lo_y = std::clamp(lo_y, 0, rows - 1);
                hi_x = std::clamp(hi_x, 0, cols - 1);
                hi_y = std::clamp(hi_y, 0, rows - 1);
                retry_hint->influence = cv::Rect(lo_x, lo_y, hi_x - lo_x + 1, hi_y - lo_y + 1);
            }
        }
        return false;
    }
    // 加权 ZNCC 只被 off-staff placement / extended evidence 消费；由 refine 按需补算
    // （同一模板/权重/线掩码/patch 与这里立即算逐位相同）。on-grid 非 extended 候选不算。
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
               0.0f};
    hit->wz_patch = best_patch;
    hit->wz_template = static_cast<int>(base + best_index);
    return true;
}

} // namespace aiaomr::measure::detail::headscan
