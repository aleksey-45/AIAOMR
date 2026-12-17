#include "internal.hpp"

#include <algorithm>
#include <string>
#include <string_view>

#include "../../internal/rescue_ablation.hpp"

namespace aiaomr::measure::detail::headscan {
namespace {

// B1：head 决策表。RESCUE-1 后保留的 4 条 rescue 规则带 B6 trace 元数据（相对顺序不变）；
// 一次执行、不短路。`solid_offstaff` 已删、`hollow_gate` 的 raw≥0.40 入口已折叠进
// whole_note_geometry（见 head_rescue_state / whole_ok），不再保留第二份判定。
constexpr RuleCheck kRuleRows[static_cast<std::size_t>(HeadRule::kCount)] = {
    {.rule_id = "head.gate.family_ncc"},
    {.rule_id = "head.rescue.solid_interior",
     .rule = "solid raw NCC >= 0.58 and ellipse interior ink >= threshold",
     .evidence = "ellipse_interior_ink",
     .rescue_kind = "interior_ink"},
    {.rule_id = "head.rescue.hollow_coverage_narrow",
     .rule = "hollow fill coverage in [0.78, 0.80) with clean ring hole shape",
     .evidence = "fill_coverage+hole_shape",
     .rescue_kind = "coverage_narrow"},
    {.rule_id = "head.rescue.whole_note_geometry",
     .rule = "HollowLarge ring geometry fallback (coverage/hole/aspect/shape/centroid)",
     .evidence = "ring_geometry(coverage,hole_ratio,aspect,circularity,centroid)",
     .rescue_kind = "whole_note_geometry"},
};

} // namespace

HeadRescueState head_rescue_state(const HeadObservation& o) {
    namespace ablation = detail::ablation;
    HeadRescueState s;
    s.raw_pass = o.hollow_family ? o.raw_ncc >= kHollowNccMin : o.raw_ncc >= kSolidNccMin;
    s.solid_interior = !ablation::disabled_by_token("head.rescue.solid_interior") &&
                       !o.hollow_family && !s.raw_pass && o.raw_ncc >= kSolidRescueNccMin &&
                       o.interior_ink >= kSolidInteriorInkMin;
    s.solid_rescue = s.solid_interior;
    // 折叠原 hollow_gate：空心救援入口 = 空心族 raw 低于家族门但 ≥0.40；仅 HollowLarge 的
    // whole_note_geometry 能最终收（HollowSmall 仍会因 whole_ok=false 被拒，行为不变）。
    s.hollow_rescue = o.hollow_family && !s.raw_pass && o.raw_ncc >= kHollowGeometryRescueNccMin;
    return s;
}

HeadDecision evaluate_head(const HeadObservation& o, const StaffSymbolOptions::NoteHeads& options) {
    namespace ablation = detail::ablation;
    HeadDecision d;
    auto& r = d.checks;
    for (std::size_t i = 0; i < r.size(); ++i) {
        r[i] = kRuleRows[i];
    }
    auto set = [&r](HeadRule rule, double score, double threshold, bool passed,
                    const char* reason) {
        RuleCheck& row = r[static_cast<std::size_t>(rule)];
        row.score = score;
        row.threshold = threshold;
        row.passed = passed;
        row.reason = reason;
    };
    const bool hollow = o.hollow_family;
    const HeadRescueState s = head_rescue_state(o);
    const bool raw = s.raw_pass;
    const bool geom = hollow && (raw || s.hollow_rescue);
    const bool solid_interior_off = ablation::disabled_by_token("head.rescue.solid_interior");
    const bool narrow_off = ablation::disabled_by_token("head.rescue.hollow_coverage_narrow");
    const bool whole_off = ablation::disabled_by_token("head.rescue.whole_note_geometry");

    // 具名检查行：全部求值（不适用记 not_applicable）；保留规则另标 trace。
    set(HeadRule::kFamilyNcc, o.raw_ncc, hollow ? kHollowNccMin : kSolidNccMin, raw,
        raw ? "family_ncc_passed" : "family_ncc_below_gate");
    const bool interior_scope = !hollow && !raw;
    set(HeadRule::kSolidInterior, o.interior_ink, kSolidInteriorInkMin,
        interior_scope ? s.solid_interior : true,
        !interior_scope                  ? "not_applicable"
        : s.solid_interior               ? "raw_and_interior_rescue_passed"
        : solid_interior_off             ? "ablation_disabled"
        : o.raw_ncc < kSolidRescueNccMin ? "raw_below_interior_rescue_floor"
                                         : "interior_ink_below_threshold");
    r[1].trace = interior_scope;
    const bool shape_clean = o.hole_stats.aspect <= kHollowShapeAspectMax &&
                             o.hole_stats.circularity >= kHollowShapeCircularityMin;
    const bool narrow = !narrow_off && geom && o.coverage >= kHollowCoverageRescueMin &&
                        o.coverage < kHollowCoverageMin && shape_clean;
    const bool narrow_scope = geom && o.coverage < kHollowCoverageMin;
    set(HeadRule::kHollowCoverageNarrow, o.coverage, kHollowCoverageRescueMin,
        !narrow_scope || narrow,
        !narrow_scope                           ? "not_applicable"
        : narrow                                ? "narrow_coverage_rescue_passed"
        : narrow_off                            ? "ablation_disabled"
        : o.coverage < kHollowCoverageRescueMin ? "coverage_below_rescue_min"
                                                : "hole_shape_not_clean");
    r[2].trace = narrow_scope;
    const bool coverage_ok = !hollow || o.coverage >= kHollowCoverageMin || narrow;
    const double measured_aspect =
        o.measured_height > 0 ? static_cast<double>(o.measured_width) / o.measured_height : 0.0;
    const bool whole_ok = !whole_off && o.group == TemplateGroup::kHollowLarge &&
                          measured_aspect >= kHollowRescueMinMeasuredAspect &&
                          measured_aspect <= kHollowRescueMaxMeasuredAspect &&
                          o.coverage >= kWholeNoteGeometryMinCoverage &&
                          o.hole_ratio >= kWholeNoteGeometryMinHoleRatio &&
                          o.hole_stats.aspect <= kHollowMaxHoleAspect &&
                          o.hole_stats.circularity >= kWholeNoteGeometryMinCircularity &&
                          o.hole_stats.centroid_offset <=
                              std::max(kHollowLargeRescueCentroidOffsetMax,
                                       kWholeNoteGeometryMaxCentroidFraction * o.measured_width);
    const bool whole_required = s.hollow_rescue;
    set(HeadRule::kWholeNoteGeometry, o.coverage, kWholeNoteGeometryMinCoverage,
        !whole_required || whole_ok,
        !whole_required ? (hollow && raw ? "not_required_raw_passed" : "not_applicable")
        : whole_off     ? "ablation_disabled"
        : !coverage_ok  ? "coverage_gate_failed"
        : whole_ok      ? "whole_note_geometry_passed"
                        : "whole_note_geometry_failed");
    r[3].trace = whole_required && o.group == TemplateGroup::kHollowLarge && coverage_ok;

    // 后置 gate（同一批观察、不写 trace）：全部求值后汇总进 Decision。
    const double ratio_min =
        o.group == TemplateGroup::kHollowSmall ? kHalfHoleRatioMin : kWholeHoleRatioMin;
    const double ratio_max =
        o.group == TemplateGroup::kHollowSmall ? kHalfHoleRatioMax : kWholeHoleRatioMax;
    const bool hole_ok = !hollow || (o.hole_ratio >= ratio_min && o.hole_ratio <= ratio_max &&
                                     !(o.hole_stats.aspect > kHollowMaxHoleAspect &&
                                       o.hole_stats.circularity < kHollowMinHoleCircularity));
    const bool shape_ok = hollow || o.solid_shape_ok;
    const double ring_min = (s.solid_rescue || s.hollow_rescue) ? kSolidRescueRingWhiteMin
                                                                : options.outer_ring_white_min;
    const bool ring_ok = o.ring_position_ok && o.ring_white_ratio >= ring_min &&
                         (!s.solid_rescue || o.ring_side_min >= kSolidRescueRingHorizontalWhiteMin);
    const bool accepted = coverage_ok && hole_ok && (!whole_required || whole_ok) && shape_ok &&
                          ring_ok && (raw || s.solid_rescue || s.hollow_rescue);

    d.accepted = accepted;
    d.hollow = hollow && accepted;
    d.rescued = accepted && !raw;
    if (accepted) {
        d.rule_id = raw ? r[0].rule_id : hollow ? r[3].rule_id : r[1].rule_id;
        d.reason = raw ? "family_ncc_passed" : hollow ? "whole_note_geometry_passed" : r[1].reason;
        return d;
    }
    // 拒绝原因：按旧检查顺序取第一道未过的门；具名 rescue 行沿用旧 reason（含 candidate 负样例）。
    if (hollow && !raw && !s.hollow_rescue) {
        d.rule_id = r[0].rule_id;
        d.reason = "family_ncc_below_gate";
    } else if (!coverage_ok) {
        d.rule_id = "head.gate.hollow_coverage";
        d.reason = r[2].reason;
    } else if (whole_required && !whole_ok) {
        d.rule_id = r[3].rule_id;
        d.reason = "whole_note_geometry_failed";
    } else if (!hole_ok) {
        d.rule_id = "head.gate.hollow_hole";
        d.reason = "hole_ratio_or_shape_failed";
    } else if (!shape_ok) {
        d.rule_id = "head.gate.solid_shape";
        d.reason = "solid_shape_too_thin";
    } else if (!ring_ok) {
        d.rule_id = "head.gate.ring";
        d.reason = "ring_gate_failed";
    } else if (!raw && !hollow) {
        d.rule_id = r[1].rule_id;
        d.reason = r[1].reason;
    } else {
        d.rule_id = r[0].rule_id;
        d.reason = "family_ncc_passed";
    }
    return d;
}

DecisionTrace head_trace(const RuleCheck& check, std::string_view target, int cell,
                         const common::Rect& box) {
    return DecisionTrace{.rule_id = check.rule_id,
                         .rule = check.rule,
                         .scope = "head",
                         .target = std::string(target),
                         .evidence = check.evidence,
                         .rescue_kind = check.rescue_kind,
                         .score = check.score,
                         .threshold = check.threshold,
                         .passed = check.passed,
                         .reason = check.reason,
                         .cell = cell,
                         .page = -1,
                         .box = box};
}

PlacementDecision evaluate_head_placement(double distance_deg, int grid_step, double gap_deg,
                                          double weighted_ncc,
                                          const StaffSymbolOptions::NoteHeads& options) {
    namespace ablation = detail::ablation;
    PlacementDecision d;
    d.tolerance_deg = (grid_step % 2) == 0 ? options.line_tol_deg : options.space_tol_deg;
    const bool outside = grid_step < -1 || grid_step > 9;
    const bool evidence_ok = weighted_ncc >= options.off_staff_min_evidence;
    const bool gap_ok = gap_deg <= options.off_staff_max_gap_deg;
    if (!outside || !evidence_ok || !gap_ok) {
        d.accepted = distance_deg <= d.tolerance_deg;
        d.rule_id = "head.gate.grid_tolerance";
        d.reason = !outside
                       ? (d.accepted ? "grid_tolerance_passed" : "grid_distance_above_tolerance")
                   : !evidence_ok ? "offstaff_evidence_below_min"
                                  : "offstaff_gap_above_max";
        return d;
    }
    const bool override_off = ablation::disabled_by_token("head.override.offstaff_tolerance");
    d.override_passed = true;
    d.tolerance_deg = std::max(d.tolerance_deg, options.off_staff_tol_deg);
    d.accepted = distance_deg <= d.tolerance_deg;
    d.rule_id = "head.override.offstaff_tolerance";
    d.reason = "offstaff_tolerance_expanded";
    d.override_check =
        RuleCheck{.rule_id = "head.override.offstaff_tolerance",
                  .rule = "off-staff grid step: expand line/space tolerance with WZNCC + gap",
                  .evidence = "weighted_zncc+grid_gap",
                  .rescue_kind = "off_staff_tolerance",
                  .score = weighted_ncc,
                  .threshold = options.off_staff_min_evidence,
                  .passed = true,
                  .trace = true,
                  .reason = "offstaff_tolerance_expanded"};
    if (override_off) {
        // 消融：不应用 off-staff 容差放宽，只按主网格容差判定；trace 仍记 attempts。
        d.override_passed = false;
        d.tolerance_deg = (grid_step % 2) == 0 ? options.line_tol_deg : options.space_tol_deg;
        d.accepted = distance_deg <= d.tolerance_deg;
        d.rule_id = "head.gate.grid_tolerance";
        d.reason = "ablation_override_disabled";
        d.override_check.passed = false;
        d.override_check.reason = "ablation_disabled";
    }
    return d;
}

} // namespace aiaomr::measure::detail::headscan
