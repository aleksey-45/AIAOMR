#include "internal.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {

namespace {

// B6：rule_id 稳定（只观测）；同一规则在 head 内唯一，汇总时按 rule_id 聚合。
constexpr const char* kRuleSolidWzncc = "head.rescue.solid_wzncc";
constexpr const char* kRuleSolidInterior = "head.rescue.solid_interior";
constexpr const char* kRuleSolidOffStaff = "head.rescue.solid_offstaff";
constexpr const char* kRuleHollowGate = "head.rescue.hollow_gate";

// 族硬门 + WZNCC/内部墨/离谱线三条救援路径；通过时写 eval 的 rescue 与 weighted_ncc。
bool gate_family(const CandidateContext& context, const HeadTemplate& head_template,
                 const cv::Rect& patch_rect, float score, CandidateEval& eval) {
    const std::string_view target = target_name(head_template.group);
    // 已确认（raw NCC 过本族硬门）的候选：记录其 WZNCC 作为同族相对门标定与诊断；
    // raw 通过时不做救援判定，行为与旧版一致（分数只进 RawNoteHead 诊断）。
    const bool raw_passed =
        head_template.hollow_family ? score >= kHollowNccMin : score >= kSolidNccMin;
    double weighted_ncc = 0.0;
    if (raw_passed) {
        weighted_ncc = weighted_zncc_best(context.ink, head_template.image, head_template.weight,
                                          context.line_mask, patch_rect, kWzLineWeight);
        if (context.scratch != nullptr) {
            context.scratch->confirmed_wz[static_cast<std::size_t>(head_template.group)].push_back(
                static_cast<float>(weighted_ncc));
        }
    }
    // 家族硬 NCC 门保留旧行为（清晰扫描/视频同判据）；只有 raw NCC 不过门时
    // 才用加权 ZNCC 复核（候选生成仍是低门 0.35，成本可控）。WZNCC 权重：墨 1.0、
    // 过渡 0.6、外环软带 0.2、更外围 0，谱线行再降权；能容忍附着符尾/连音弧/横梁的
    // 额外墨迹，又惩罚“外圈被填满”的黑块/梁端假阳。
    bool solid_rescue = false;
    bool hollow_rescue = false;
    if (head_template.hollow_family) {
        if (score < kHollowNccMin) {
            const bool group_ok = head_template.group == TemplateGroup::kHollowSmall ||
                                  head_template.group == TemplateGroup::kHollowLarge;
            const bool floor_ok = score >= kHollowGeometryRescueNccMin;
            record_trace(context, kRuleHollowGate,
                         "hollow raw NCC < family gate -> geometry rescue candidate", target,
                         "raw_ncc", "geometry", score, kHollowGeometryRescueNccMin,
                         group_ok && floor_ok,
                         !group_ok   ? "hollow_group_not_rescuable"
                         : !floor_ok ? "hollow_raw_below_rescue_floor"
                                     : "hollow_geometry_rescue_candidate",
                         patch_rect);
            if (!group_ok || !floor_ok) {
                return false;
            }
            weighted_ncc =
                weighted_zncc_best(context.ink, head_template.image, head_template.weight,
                                   context.line_mask, patch_rect, kWzLineWeight);
            hollow_rescue = true;
        }
    } else if (score < kSolidNccMin) {
        weighted_ncc = weighted_zncc_best(context.ink, head_template.image, head_template.weight,
                                          context.line_mask, patch_rect, kWzLineWeight);
        const double wz_min =
            context.scratch != nullptr
                ? relative_wz_min(*context.scratch, head_template.group, kSolidHeadWzMin)
                : kSolidHeadWzMin;
        const bool by_wzncc = weighted_ncc >= wz_min;
        record_trace(context, kRuleSolidWzncc,
                     "solid raw NCC < family gate -> weighted ZNCC >= threshold", target,
                     "weighted_zncc", "wzncc", weighted_ncc, wz_min, by_wzncc,
                     by_wzncc ? "wzncc_rescue_passed" : "wzncc_below_threshold", patch_rect);
        const double interior =
            solid_interior_ink_ratio(context.binary, patch_rect, head_template, context.deg);
        const bool by_interior = score >= kSolidRescueNccMin && interior >= kSolidInteriorInkMin;
        record_trace(context, kRuleSolidInterior,
                     "solid raw NCC >= 0.58 and ellipse interior ink >= threshold", target,
                     "ellipse_interior_ink", "interior_ink", interior, kSolidInteriorInkMin,
                     by_interior,
                     by_interior                  ? "raw_and_interior_rescue_passed"
                     : score < kSolidRescueNccMin ? "raw_below_interior_rescue_floor"
                                                  : "interior_ink_below_threshold",
                     patch_rect);
        // 合法谱线外符头（上方/下方延伸音）常被裁片边缘/光束削弱 raw NCC；这类候选
        // 只在“离谱外线 ≥0.75deg”的位置放宽，并且要求椭圆内部实心墨≥0.86（休止钩/
        // 梁端内部发白，过不了）。最终 off-staff 容差闸在 staff_symbols 里再验一次。
        const double patch_cy = static_cast<double>(patch_rect.y) + patch_rect.height / 2.0;
        const bool off_staff_position =
            patch_cy < static_cast<double>(context.staff_lines.front()) - 0.75 * context.deg ||
            patch_cy > static_cast<double>(context.staff_lines.back()) + 0.75 * context.deg;
        const bool by_off_staff =
            off_staff_position && score >= 0.42 && interior >= kOffStaffInteriorInkMin;
        if (off_staff_position) {
            record_trace(
                context, kRuleSolidOffStaff,
                "off-staff position: raw NCC >= 0.42 and ellipse interior ink >= threshold", target,
                "ellipse_interior_ink+off_staff_position", "off_staff", interior,
                kOffStaffInteriorInkMin, by_off_staff,
                by_off_staff   ? "offstaff_rescue_passed"
                : score < 0.42 ? "raw_below_offstaff_floor"
                               : "interior_ink_below_threshold",
                patch_rect);
        }
        if (!by_wzncc && !by_interior && !by_off_staff) {
            return false;
        }
        solid_rescue = true;
    }
    (void)solid_rescue;
    eval.weighted_ncc = weighted_ncc;
    eval.solid_rescue = solid_rescue;
    eval.hollow_rescue = hollow_rescue;
    return true;
}

// 模板中心初值；救援候选再用模板椭圆内墨迹质心修正（附着符尾/连音弧会让峰值偏移 1–3px）。
void locate_measured_center(const CandidateContext& context, const HeadTemplate& head_template,
                            const cv::Rect& patch_rect, CandidateEval& eval) {
    eval.measured_width = head_template.image.cols;
    eval.measured_height = head_template.image.rows;
    eval.measured_cx = static_cast<double>(patch_rect.x) + head_template.image.cols / 2.0;
    eval.measured_cy = static_cast<double>(patch_rect.y) + head_template.image.rows / 2.0;
    // WZNCC/回退救援候选：用模板椭圆内的墨迹质心修正中心（附着符尾/连音弧会让
    // matchTemplate 峰值偏移 1–3px，附着墨迹会让中心偏离网格）。
    if (eval.solid_rescue || eval.hollow_rescue) {
        const double a_px = std::max(
            1.0, static_cast<double>(std::lround(0.5 * head_template.width_deg * context.deg)));
        const double b_px = std::max(
            1.0, static_cast<double>(std::lround(0.5 * head_template.height_deg * context.deg)));
        const cv::Mat& ellipse =
            cached_ellipse_mask(context.masks, head_template.image.cols, head_template.image.rows,
                                head_template.image.cols / 2.0, head_template.image.rows / 2.0,
                                a_px, b_px, head_template.angle_deg);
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
            eval.measured_cx = patch_rect.x + sum_x / count;
            eval.measured_cy = patch_rect.y + sum_y / count;
        }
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
bool ring_position_allowed(const CandidateContext& context, const CandidateEval& eval) {
    if (context.ring_exemption == nullptr || context.ring_exemption->empty()) {
        return true;
    }
    const int mx = std::clamp(static_cast<int>(std::lround(eval.measured_cx)), 0,
                              context.ring_exemption->cols - 1);
    const int my = std::clamp(static_cast<int>(std::lround(eval.measured_cy)), 0,
                              context.ring_exemption->rows - 1);
    if (context.ring_exemption->at<uint8_t>(my, mx) != 0) {
        return false;
    }
    return true;
}

// 救援候选（实心符头与符尾/连音弧粘连）外圈白环会被粘连笔迹占掉一部分，用更松的下限；
// 横梁交汇/黑块仍会在更低的白比例上被拒。
bool outer_ring_ok(const CandidateContext& context, const HeadTemplate& head_template,
                   const CandidateEval& eval) {
    const double ring_white_min = (eval.solid_rescue || eval.hollow_rescue)
                                      ? kSolidRescueRingWhiteMin
                                      : context.options.outer_ring_white_min;
    RingSides sides;
    if (!outer_ring_is_white(context.binary, context.line_mask, context.ring_exemption,
                             eval.measured_cx, eval.measured_cy, eval.measured_width,
                             eval.measured_height, head_template.angle_deg,
                             context.options.outer_ring_scale, ring_white_min, &sides)) {
        return false;
    }
    // 救援候选额外要求横向两侧白：横向实心带（梁）的端头/梁体左右都是墨，不可能是符头。
    if (eval.solid_rescue &&
        std::min(sides.white[0], sides.white[1]) < kSolidRescueRingHorizontalWhiteMin) {
        return false;
    }
    if (std::getenv("AIAOMR_RING_DEBUG") != nullptr) {
        std::fprintf(stderr, "ring cx=%.1f cy=%.1f rescue=%d L=%.2f R=%.2f U=%.2f D=%.2f\n",
                     eval.measured_cx, eval.measured_cy, eval.solid_rescue ? 1 : 0, sides.white[0],
                     sides.white[1], sides.white[2], sides.white[3]);
    }
    return true;
}

} // namespace

void record_trace(const CandidateContext& context, const char* rule_id, const char* rule,
                  std::string_view target, std::string_view evidence, std::string_view rescue_kind,
                  double score, double threshold, bool passed, std::string_view reason,
                  const cv::Rect& patch_rect) {
    if (context.trace == nullptr) {
        return;
    }
    DecisionTrace trace;
    trace.rule_id = rule_id;
    trace.rule = rule;
    trace.scope = "head";
    trace.target = target;
    trace.evidence = evidence;
    trace.rescue_kind = rescue_kind;
    trace.score = score;
    trace.threshold = threshold;
    trace.passed = passed;
    trace.accepted = false;
    trace.reason = reason;
    trace.cell = context.cell;
    trace.page = -1;
    trace.box = common::Rect{patch_rect.x, patch_rect.y, patch_rect.width, patch_rect.height};
    context.trace->push_back(std::move(trace));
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

bool verify_candidate(const CandidateContext& context, const HeadTemplate& head_template,
                      const cv::Rect& patch_rect, float score, Hit* hit) {
    CandidateEval eval;
    if (!gate_family(context, head_template, patch_rect, score, eval)) {
        return false;
    }
    locate_measured_center(context, head_template, patch_rect, eval);
    if (head_template.hollow_family) {
        measure_hollow_geometry(context, head_template, patch_rect, eval);
    }
    eval.accept_score = score;
    if (head_template.hollow_family &&
        !accept_hollow_candidate(context, head_template, patch_rect, eval)) {
        return false;
    }
    if (!eval.hollow && !solid_enough(context.binary, patch_rect)) {
        return false;
    }
    if (!ring_position_allowed(context, eval)) {
        return false;
    }
    if (!outer_ring_ok(context, head_template, eval)) {
        return false;
    }
    *hit = Hit{static_cast<float>(eval.measured_cx),
               static_cast<float>(eval.measured_cy),
               static_cast<float>(eval.accept_score),
               static_cast<float>(score),
               head_template.angle_deg,
               head_template.width_deg,
               head_template.height_deg,
               eval.hollow,
               eval.solid_rescue || eval.hollow_rescue,
               eval.measured_width,
               eval.measured_height,
               static_cast<float>(score),
               static_cast<float>(eval.weighted_ncc)};
    return true;
}

} // namespace aiaomr::measure::detail::headscan
