#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {

namespace {

// 模板中心初值；救援候选再用模板椭圆内墨迹质心修正（附着符尾/连音弧会让峰值偏移 1–3px）。
void locate_measured_center(const CandidateContext& context, const HeadTemplate& head_template,
                            const cv::Rect& patch_rect, HeadObservation& observation, bool rescue) {
    observation.measured_width = head_template.image.cols;
    observation.measured_height = head_template.image.rows;
    observation.measured_cx = static_cast<double>(patch_rect.x) + head_template.image.cols / 2.0;
    observation.measured_cy = static_cast<double>(patch_rect.y) + head_template.image.rows / 2.0;
    // WZNCC/回退救援候选：用模板椭圆内的墨迹质心修正中心（附着符尾/连音弧会让
    // matchTemplate 峰值偏移 1–3px，附着墨迹会让中心偏离网格）。
    if (!rescue) {
        return;
    }
    const double a_px = std::max(
        1.0, static_cast<double>(std::lround(0.5 * head_template.width_deg * context.deg)));
    const double b_px = std::max(
        1.0, static_cast<double>(std::lround(0.5 * head_template.height_deg * context.deg)));
    const cv::Mat& ellipse =
        cached_ellipse_mask(context.masks, head_template.image.cols, head_template.image.rows,
                            head_template.image.cols / 2.0, head_template.image.rows / 2.0, a_px,
                            b_px, head_template.angle_deg);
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

// 负形：四分休止是细折线，墨迹填不满其凸包；实心符头应接近实心。
bool solid_enough(const cv::Mat& binary, const cv::Rect& patch_rect) {
    const cv::Mat patch_bin = binary(patch_rect);
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(patch_bin, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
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
    if (best_solidity > 0.0 && best_solidity < 0.62) {
        return false;
    }
    return true;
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
                                  float score) {
    HeadObservation observation;
    observation.group = head_template.group;
    observation.hollow_family = head_template.hollow_family;
    observation.raw_ncc = score;
    observation.weighted_ncc =
        weighted_zncc_best(context.ink, head_template.image, head_template.weight,
                           context.line_mask, patch_rect, kWzLineWeight);
    const double patch_cy = static_cast<double>(patch_rect.y) + patch_rect.height / 2.0;
    observation.off_staff_position =
        patch_cy < static_cast<double>(context.staff_lines.front()) - 0.75 * context.deg ||
        patch_cy > static_cast<double>(context.staff_lines.back()) + 0.75 * context.deg;
    if (!head_template.hollow_family) {
        observation.interior_ink =
            solid_interior_ink_ratio(context.binary, patch_rect, head_template, context.deg);
        observation.solid_shape_ok = solid_enough(context.binary, patch_rect);
    }
    const HeadRescueState rescue = head_rescue_state(observation);
    locate_measured_center(context, head_template, patch_rect, observation,
                           rescue.solid_rescue || rescue.hollow_rescue);
    if (observation.hollow_family) {
        // 统计口径与旧实现一致：只有过族门/空心门的候选计入 hollow_checked；观察仍全量测量。
        if (context.stats != nullptr && (rescue.raw_pass || rescue.hollow_gate)) {
            ++context.stats->hollow_checked;
        }
        measure_hollow_geometry(context, head_template, patch_rect, observation);
    }
    RingSides sides;
    observation.ring_white_ratio = outer_ring_white_ratio(
        context.binary, context.line_mask, context.ring_exemption, observation.measured_cx,
        observation.measured_cy, observation.measured_width, observation.measured_height,
        head_template.angle_deg, context.options.outer_ring_scale, &sides);
    observation.ring_side_min = std::min(sides.white[0], sides.white[1]);
    observation.ring_position_ok = ring_position_allowed(context, observation);
    if (std::getenv("AIAOMR_RING_DEBUG") != nullptr) {
        std::fprintf(stderr, "ring cx=%.1f cy=%.1f rescue=%d L=%.2f R=%.2f U=%.2f D=%.2f\n",
                     observation.measured_cx, observation.measured_cy, rescue.solid_rescue ? 1 : 0,
                     sides.white[0], sides.white[1], sides.white[2], sides.white[3]);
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

bool verify_candidate(const CandidateContext& context, const HeadTemplate& head_template,
                      const cv::Rect& patch_rect, float score, Hit* hit) {
    const HeadObservation observation =
        observe_candidate(context, head_template, patch_rect, score);
    const HeadDecision decision = evaluate_head(observation, context.options);
    emit_head_traces(context, head_template, decision, patch_rect);
    if (!decision.accepted) {
        return false;
    }
    *hit = Hit{static_cast<float>(observation.measured_cx),
               static_cast<float>(observation.measured_cy),
               static_cast<float>(decision.hollow ? observation.coverage : observation.raw_ncc),
               static_cast<float>(observation.raw_ncc),
               head_template.angle_deg,
               head_template.width_deg,
               head_template.height_deg,
               decision.hollow,
               decision.rescued,
               observation.measured_width,
               observation.measured_height,
               static_cast<float>(observation.weighted_ncc)};
    return true;
}

} // namespace aiaomr::measure::detail::headscan
