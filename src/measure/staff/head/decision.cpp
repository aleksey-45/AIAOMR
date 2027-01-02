#include "internal.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace aiaomr::measure::detail::headscan {
namespace {

// B1：head 决策表。4 条具名检查规则带 B6 trace 元数据（相对顺序不变）；一次执行、不短路。
// 实心内部墨 / 空心覆盖率窄带 / HollowLarge 几何检查都在本表求值，不保留第二份判定。
constexpr RuleCheck kRuleRows[static_cast<std::size_t>(HeadRule::kCount)] = {
    {.rule_id = "head.gate.family_ncc"},
    {.rule_id = "head.check.solid_interior",
     .rule = "solid raw NCC >= 0.55 and ellipse interior ink >= threshold",
     .evidence = "ellipse_interior_ink",
     .check_kind = "interior_ink"},
    {.rule_id = "head.check.hollow_coverage_narrow",
     .rule = "hollow fill coverage in [0.68, 0.70) with clean ring hole shape",
     .evidence = "fill_coverage+hole_shape",
     .check_kind = "coverage_narrow"},
    {.rule_id = "head.check.whole_note_geometry",
     .rule = "HollowLarge ring geometry fallback (coverage/hole/aspect/shape/centroid)",
     .evidence = "ring_geometry(coverage,hole_ratio,aspect,circularity,centroid)",
     .check_kind = "whole_note_geometry"},
};

} // namespace

HeadCheckState head_check_state(const HeadObservation& o) {
    HeadCheckState s;
    s.raw_pass = o.hollow_family ? o.raw_ncc >= kHollowNccMin : o.raw_ncc >= kSolidNccMin;
    s.solid_interior = !o.hollow_family && !s.raw_pass && o.raw_ncc >= kSolidCheckNccMin &&
                       o.interior_ink >= kSolidInteriorInkMin;
    s.solid_extended = s.solid_interior;
    // 空心几何入口 = 空心族 raw 低于家族门但 ≥0.40；仅 HollowLarge 的 whole_note_geometry
    // 能最终收（HollowSmall 仍会因 whole_ok=false 被拒，行为不变）。
    s.hollow_extended = o.hollow_family && !s.raw_pass && o.raw_ncc >= kHollowGeometryCheckNccMin;
    return s;
}

HeadDecision evaluate_head(const HeadObservation& o, const StaffSymbolOptions::NoteHeads& options) {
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
    const HeadCheckState s = head_check_state(o);
    const bool raw = s.raw_pass;
    const bool geom = hollow && (raw || s.hollow_extended);

    // 具名检查行：全部求值（不适用记 not_applicable）；6 条保留规则另标 trace。
    set(HeadRule::kFamilyNcc, o.raw_ncc, hollow ? kHollowNccMin : kSolidNccMin, raw,
        raw ? "family_ncc_passed" : "family_ncc_below_gate");
    const bool interior_scope = !hollow && !raw;
    set(HeadRule::kSolidInterior, o.interior_ink, kSolidInteriorInkMin,
        interior_scope ? s.solid_interior : true,
        !interior_scope                 ? "not_applicable"
        : s.solid_interior              ? "raw_and_interior_check_passed"
        : o.raw_ncc < kSolidCheckNccMin ? "raw_below_interior_check_floor"
                                        : "interior_ink_below_threshold");
    r[1].trace = interior_scope;
    const bool shape_clean = o.hole_stats.aspect <= kHollowShapeAspectMax &&
                             o.hole_stats.circularity >= kHollowShapeCircularityMin;
    const bool narrow = geom && o.coverage >= kHollowCoverageCheckMin &&
                        o.coverage < kHollowCoverageMin && shape_clean;
    const bool narrow_scope = geom && o.coverage < kHollowCoverageMin;
    set(HeadRule::kHollowCoverageNarrow, o.coverage, kHollowCoverageCheckMin,
        !narrow_scope || narrow,
        !narrow_scope                          ? "not_applicable"
        : narrow                               ? "narrow_coverage_check_passed"
        : o.coverage < kHollowCoverageCheckMin ? "coverage_below_check_min"
                                               : "hole_shape_not_clean");
    r[2].trace = narrow_scope;
    const bool coverage_ok = !hollow || o.coverage >= kHollowCoverageMin || narrow;
    const double measured_aspect =
        o.measured_height > 0 ? static_cast<double>(o.measured_width) / o.measured_height : 0.0;
    const bool whole_ok =
        o.group == TemplateGroup::kHollowLarge &&
        measured_aspect >= kHollowCheckMinMeasuredAspect &&
        measured_aspect <= kHollowCheckMaxMeasuredAspect &&
        o.coverage >= kWholeNoteGeometryMinCoverage &&
        o.hole_ratio >= kWholeNoteGeometryMinHoleRatio &&
        o.hole_stats.aspect <= kHollowMaxHoleAspect &&
        o.hole_stats.circularity >= kWholeNoteGeometryMinCircularity &&
        o.hole_stats.centroid_offset <= kWholeNoteGeometryMaxCentroidFraction * o.measured_width;
    const bool whole_required = s.hollow_extended;
    set(HeadRule::kWholeNoteGeometry, o.coverage, kWholeNoteGeometryMinCoverage,
        !whole_required || whole_ok,
        !whole_required ? (hollow && raw ? "not_required_raw_passed" : "not_applicable")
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
    const double ring_min = (s.solid_extended || s.hollow_extended) ? kSolidCheckRingWhiteMin
                                                                    : options.outer_ring_white_min;
    // 和弦成员（被已接受邻头上下夹住/错位同列）：两侧白被邻头/共享符干占用是结构性的，
    // 横向侧白门不再作为拒绝依据；仍要求 ring≥ring_min 与其它全部门。独立符头不变。
    const bool ring_ok = o.ring_position_ok && o.ring_white_ratio >= ring_min &&
                         (!s.solid_extended || o.chord_member ||
                          o.ring_side_min >= kSolidCheckRingHorizontalWhiteMin ||
                          o.ring_side_max >= kSolidCheckRingHorizontalWhiteMin ||
                          (o.chord_overlap && !o.chord_member &&
                           o.ring_side_max >= kSolidCheckRingOverlapSideWhiteMin));
    const bool accepted = coverage_ok && hole_ok && (!whole_required || whole_ok) && shape_ok &&
                          ring_ok && (raw || s.solid_extended || s.hollow_extended);

    d.accepted = accepted;
    d.hollow = hollow && accepted;
    d.extended = accepted && !raw;
    if (accepted) {
        d.rule_id = raw ? r[0].rule_id : hollow ? r[3].rule_id : r[1].rule_id;
        d.reason = raw ? "family_ncc_passed" : hollow ? "whole_note_geometry_passed" : r[1].reason;
        return d;
    }
    // 拒绝原因：按旧检查顺序取第一道未过的门；具名检查行沿用旧 reason（含 candidate 负样例）。
    if (hollow && !raw && !s.hollow_extended) {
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
                         .check_kind = check.check_kind,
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
    d.placement_passed = true;
    d.tolerance_deg = std::max(d.tolerance_deg, options.off_staff_tol_deg);
    d.accepted = distance_deg <= d.tolerance_deg;
    d.rule_id = "head.placement.offstaff_tolerance";
    d.reason = "offstaff_tolerance_expanded";
    d.placement_check =
        RuleCheck{.rule_id = "head.placement.offstaff_tolerance",
                  .rule = "off-staff grid step: expand line/space tolerance with WZNCC + gap",
                  .evidence = "weighted_zncc+grid_gap",
                  .check_kind = "off_staff_tolerance",
                  .score = weighted_ncc,
                  .threshold = options.off_staff_min_evidence,
                  .passed = true,
                  .trace = true,
                  .reason = "offstaff_tolerance_expanded"};
    return d;
}

} // namespace aiaomr::measure::detail::headscan
