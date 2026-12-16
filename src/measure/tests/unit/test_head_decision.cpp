// B1：head 符头 OCVDE 决策表单测（不改判定/阈值/JSON 字节）：
// - 具名检查行全部求值（不短路），Decision 产出 accept/rescue/reject + rule_id/reason；
// - 旧 rescue 分支不再对 raw 通过候选触发；被删规则名不再出现；
// - 保留规则 id 与 B6 预算声明同源；placement override 查表；
// - Decision 的 accepted/rejected 与 evidence accepted/rejected 语义一致。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../evidence/trace_json.hpp"
#include "../../internal/evidence_semantics.hpp"
#include "../../staff/head/internal.hpp"
#include "../../staff/symbols/internal.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace headscan = aiaomr::measure::detail::headscan;
namespace staff = aiaomr::measure::detail::staff;
namespace detail = aiaomr::measure::detail;

namespace {

using Rule = headscan::HeadRule;
using Group = headscan::TemplateGroup;
constexpr double kDeg = 20.0;

const measure::StaffSymbolOptions::NoteHeads kOptions{};

const headscan::RuleCheck& row(const headscan::HeadDecision& decision, Rule rule) {
    return decision.checks[static_cast<std::size_t>(rule)];
}

bool has_reason(const headscan::HeadDecision& decision, Rule rule, const char* reason) {
    return std::string(row(decision, rule).reason) == reason;
}

std::vector<std::string> trace_ids(const headscan::HeadDecision& decision) {
    std::vector<std::string> ids;
    for (const headscan::RuleCheck& check : decision.checks) {
        if (check.trace) {
            ids.push_back(check.rule_id);
        }
    }
    return ids;
}

headscan::HeadObservation solid(double raw_ncc, double interior_ink) {
    headscan::HeadObservation o;
    o.group = Group::kSolid;
    o.hollow_family = false;
    o.raw_ncc = raw_ncc;
    o.weighted_ncc = raw_ncc;
    o.interior_ink = interior_ink;
    o.solid_shape_ok = true;
    o.ring_position_ok = true;
    o.ring_white_ratio = 0.90;
    o.ring_side_min = 0.90;
    return o;
}

headscan::HeadObservation hollow(Group group, double raw_ncc) {
    headscan::HeadObservation o;
    o.group = group;
    o.hollow_family = true;
    o.raw_ncc = raw_ncc;
    o.weighted_ncc = raw_ncc;
    o.coverage = 0.90;
    o.hole_ratio = group == Group::kHollowSmall ? 0.35 : 0.30;
    o.hole_stats.aspect = 1.60;
    o.hole_stats.circularity = 0.80;
    o.hole_stats.centroid_offset = 0.80;
    o.measured_width = 40;
    o.measured_height = 22;
    o.solid_shape_ok = true;
    o.ring_position_ok = true;
    o.ring_white_ratio = 0.90;
    o.ring_side_min = 0.90;
    return o;
}

bool contains(const std::vector<std::string>& values, const char* needle) {
    return std::find(values.begin(), values.end(), needle) != values.end();
}

} // namespace

TEST_CASE("B1 head decision table: raw 通过直接 accept，全部检查行求值且不触发 rescue trace",
          "[measure][staff][decision]") {
    const headscan::HeadDecision d = headscan::evaluate_head(solid(0.80, 0.90), kOptions);
    CHECK(d.accepted);
    CHECK_FALSE(d.rescued);
    CHECK_FALSE(d.hollow);
    CHECK(std::string(d.rule_id) == "head.gate.family_ncc");
    CHECK(std::string(d.reason) == "family_ncc_passed");
    CHECK(trace_ids(d).empty()); // 旧 rescue 分支不得对 raw 通过候选触发

    // 全部具名检查行都执行并留下 rule_id + reason（不短路）。
    for (const headscan::RuleCheck& check : d.checks) {
        CHECK(std::string(check.rule_id).rfind("head.", 0) == 0);
        CHECK_FALSE(std::string(check.reason).empty());
    }
    CHECK(row(d, Rule::kFamilyNcc).passed);
    // 不适用行记 passed=true + not_applicable（不误报失败；被拒时失败行才是原因）。
    CHECK(row(d, Rule::kSolidInterior).passed);
    CHECK(has_reason(d, Rule::kSolidInterior, "not_applicable"));
    CHECK(row(d, Rule::kSolidOffStaff).passed);
    CHECK(has_reason(d, Rule::kSolidOffStaff, "not_applicable"));
    CHECK(row(d, Rule::kHollowGate).passed);
    CHECK(has_reason(d, Rule::kHollowGate, "not_applicable"));
    CHECK(row(d, Rule::kHollowCoverageNarrow).passed);
    CHECK(has_reason(d, Rule::kHollowCoverageNarrow, "not_applicable"));
    CHECK(row(d, Rule::kWholeNoteGeometry).passed);
    CHECK(has_reason(d, Rule::kWholeNoteGeometry, "not_applicable"));
    // accepted 候选所有检查行都通过（一次执行、不短路后的完整检查集）。
    for (const headscan::RuleCheck& check : d.checks) {
        CHECK(check.passed);
    }
}

TEST_CASE("B1 head decision table: 实心两条 rescue 规则与共享谓词", "[measure][staff][decision]") {
    SECTION("内部实心墨 rescue") {
        const headscan::HeadDecision d = headscan::evaluate_head(solid(0.60, 0.90), kOptions);
        CHECK(d.accepted);
        CHECK(d.rescued);
        CHECK_FALSE(d.hollow);
        CHECK(std::string(d.rule_id) == "head.rescue.solid_interior");
        CHECK(row(d, Rule::kSolidInterior).passed);
        CHECK(has_reason(d, Rule::kSolidInterior, "raw_and_interior_rescue_passed"));
        CHECK(row(d, Rule::kSolidOffStaff).trace == false); // 不在谱线外，不记录该行
        const std::vector<std::string> ids = trace_ids(d);
        REQUIRE(ids.size() == 1);
        CHECK(ids[0] == "head.rescue.solid_interior");
    }
    SECTION("离谱线 rescue：内部墨不够 raw 门，但离谱线门放行") {
        headscan::HeadObservation o = solid(0.50, 0.90);
        o.off_staff_position = true;
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK(d.accepted);
        CHECK(d.rescued);
        CHECK(std::string(d.rule_id) == "head.rescue.solid_offstaff");
        CHECK_FALSE(row(d, Rule::kSolidInterior).passed);
        CHECK(has_reason(d, Rule::kSolidInterior, "raw_below_interior_rescue_floor"));
        CHECK(row(d, Rule::kSolidOffStaff).passed);
        CHECK(has_reason(d, Rule::kSolidOffStaff, "offstaff_rescue_passed"));
        const std::vector<std::string> ids = trace_ids(d);
        REQUIRE(ids.size() == 2);
        CHECK(ids[0] == "head.rescue.solid_interior");
        CHECK(ids[1] == "head.rescue.solid_offstaff");
    }
    SECTION("离谱线但内部墨不足：两条 rescue 都失败并给出原因") {
        headscan::HeadObservation o = solid(0.50, 0.50);
        o.off_staff_position = true;
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK_FALSE(d.rescued);
        CHECK(std::string(d.rule_id) == "head.rescue.solid_interior");
        CHECK(std::string(d.reason) == "raw_below_interior_rescue_floor");
        CHECK(has_reason(d, Rule::kSolidOffStaff, "interior_ink_below_threshold"));
        CHECK(row(d, Rule::kSolidOffStaff).trace);
    }
}

TEST_CASE("B1 head decision table: rescue 行通过但后置门拒绝（被拒候选有 reason）",
          "[measure][staff][decision]") {
    SECTION("外圈白环不足：规则行仍 passed，Decision 归因 gate") {
        headscan::HeadObservation o = solid(0.60, 0.90);
        o.ring_white_ratio = 0.20; // < 救援白环门 0.30
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(row(d, Rule::kSolidInterior).passed);
        CHECK(row(d, Rule::kSolidInterior).trace);
        CHECK(std::string(d.rule_id) == "head.gate.ring");
        CHECK(std::string(d.reason) == "ring_gate_failed");
    }
    SECTION("实心救援横向两侧被墨占（梁端形态）") {
        headscan::HeadObservation o = solid(0.60, 0.90);
        o.ring_side_min = 0.50; // < 0.70
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.gate.ring");
    }
    SECTION("实心凸包实心度不足") {
        headscan::HeadObservation o = solid(0.80, 0.90);
        o.solid_shape_ok = false;
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.gate.solid_shape");
        CHECK(std::string(d.reason) == "solid_shape_too_thin");
    }
    SECTION("中心落在临时记号豁免区") {
        headscan::HeadObservation o = solid(0.80, 0.90);
        o.ring_position_ok = false;
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.gate.ring");
    }
}

TEST_CASE("B1 head decision table: 空心 raw 通过 / 窄带覆盖率 / 洞形状门",
          "[measure][staff][decision]") {
    SECTION("空心 raw 通过：不要求 whole_note_geometry，也不触发 rescue trace") {
        const headscan::HeadDecision d =
            headscan::evaluate_head(hollow(Group::kHollowLarge, 0.60), kOptions);
        CHECK(d.accepted);
        CHECK(d.hollow);
        CHECK_FALSE(d.rescued);
        CHECK(std::string(d.rule_id) == "head.gate.family_ncc");
        CHECK(trace_ids(d).empty());
        CHECK(row(d, Rule::kHollowGate).passed);
        CHECK(row(d, Rule::kWholeNoteGeometry).passed);
        CHECK(has_reason(d, Rule::kWholeNoteGeometry, "not_required_raw_passed"));
    }
    SECTION("覆盖率 [0.78,0.80) 窄带 + 干净环洞形状 → 窄带 rescue") {
        headscan::HeadObservation o = hollow(Group::kHollowSmall, 0.60);
        o.coverage = 0.79;
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK(d.accepted);
        CHECK(d.hollow);
        CHECK_FALSE(d.rescued); // raw 通过，不是 rescue 进入
        CHECK(std::string(d.rule_id) == "head.gate.family_ncc");
        CHECK(row(d, Rule::kHollowCoverageNarrow).passed);
        CHECK(row(d, Rule::kHollowCoverageNarrow).trace);
        CHECK(has_reason(d, Rule::kHollowCoverageNarrow, "narrow_coverage_rescue_passed"));
    }
    SECTION("覆盖率 [0.78,0.80) 但洞形状不干净 → 拒，走 coverage gate") {
        headscan::HeadObservation o = hollow(Group::kHollowSmall, 0.60);
        o.coverage = 0.79;
        o.hole_stats.aspect = 2.50; // > 2.2：不是干净椭圆环
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(row(d, Rule::kHollowCoverageNarrow).trace);
        CHECK(has_reason(d, Rule::kHollowCoverageNarrow, "hole_shape_not_clean"));
        CHECK(std::string(d.rule_id) == "head.gate.hollow_coverage");
        CHECK(std::string(d.reason) == "hole_shape_not_clean");
    }
    SECTION("覆盖率低于窄带下限") {
        headscan::HeadObservation o = hollow(Group::kHollowLarge, 0.60);
        o.coverage = 0.70;
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.gate.hollow_coverage");
        CHECK(std::string(d.reason) == "coverage_below_rescue_min");
    }
    SECTION("洞面积比例超家族区间 / 洞过于细长") {
        headscan::HeadObservation o = hollow(Group::kHollowLarge, 0.60);
        o.hole_ratio = 0.10; // < 0.20
        headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.gate.hollow_hole");
        o = hollow(Group::kHollowLarge, 0.60);
        o.hole_stats.aspect = 3.20;
        o.hole_stats.circularity = 0.40;
        d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.gate.hollow_hole");
    }
}

TEST_CASE("B1 head decision table: 空心 rescue 只保留 whole_note_geometry 几何兜底",
          "[measure][staff][decision]") {
    SECTION("HollowLarge 几何兜底通过 → rescue") {
        const headscan::HeadDecision d =
            headscan::evaluate_head(hollow(Group::kHollowLarge, 0.45), kOptions);
        CHECK(d.accepted);
        CHECK(d.rescued);
        CHECK(d.hollow);
        CHECK(std::string(d.rule_id) == "head.rescue.whole_note_geometry");
        CHECK(std::string(d.reason) == "whole_note_geometry_passed");
        CHECK(row(d, Rule::kHollowGate).passed);
        CHECK(row(d, Rule::kHollowGate).trace);
        CHECK(row(d, Rule::kWholeNoteGeometry).passed);
        CHECK(row(d, Rule::kWholeNoteGeometry).trace);
        const std::vector<std::string> ids = trace_ids(d);
        REQUIRE(ids.size() == 2);
        CHECK(ids[0] == "head.rescue.hollow_gate");
        CHECK(ids[1] == "head.rescue.whole_note_geometry");
    }
    SECTION("几何不成立（洞不够圆）→ whole_note_geometry 拒绝") {
        headscan::HeadObservation o = hollow(Group::kHollowLarge, 0.45);
        o.hole_stats.circularity = 0.50; // < 0.65
        const headscan::HeadDecision d = headscan::evaluate_head(o, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.rescue.whole_note_geometry");
        CHECK(std::string(d.reason) == "whole_note_geometry_failed");
        CHECK(row(d, Rule::kWholeNoteGeometry).trace);
        CHECK_FALSE(row(d, Rule::kWholeNoteGeometry).passed);
    }
    SECTION("raw 低于空心几何救援下限 0.40 → hollow_gate 拒绝") {
        const headscan::HeadDecision d =
            headscan::evaluate_head(hollow(Group::kHollowLarge, 0.35), kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.rescue.hollow_gate");
        CHECK(std::string(d.reason) == "hollow_raw_below_rescue_floor");
        CHECK(row(d, Rule::kHollowGate).trace);
        CHECK_FALSE(row(d, Rule::kHollowGate).passed);
    }
    SECTION("HollowSmall 不走 whole-note 兜底") {
        const headscan::HeadDecision d =
            headscan::evaluate_head(hollow(Group::kHollowSmall, 0.45), kOptions);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "head.rescue.whole_note_geometry");
        CHECK_FALSE(row(d, Rule::kWholeNoteGeometry).trace); // 旧实现小号不写该 trace
    }
}

TEST_CASE("B1 head decision table: placement 容差与 off-staff override 查表",
          "[measure][staff][decision]") {
    SECTION("网格内：不触发 override") {
        const headscan::PlacementDecision d =
            headscan::evaluate_head_placement(0.15, 0, 0.0, 0.90, kOptions);
        CHECK(d.accepted);
        CHECK_FALSE(d.override_passed);
        CHECK(d.tolerance_deg == Catch::Approx(kOptions.line_tol_deg));
        CHECK(std::string(d.rule_id) == "head.gate.grid_tolerance");
    }
    SECTION("离谱线 + WZNCC + gap 都过 → 放宽容差并给出 override 表行") {
        const headscan::PlacementDecision d =
            headscan::evaluate_head_placement(0.35, 12, 2.0, 0.90, kOptions);
        CHECK(d.override_passed);
        CHECK(d.accepted);
        CHECK(d.tolerance_deg == Catch::Approx(kOptions.off_staff_tol_deg));
        CHECK(std::string(d.rule_id) == "head.override.offstaff_tolerance");
        CHECK(std::string(d.override_check.rule_id) == "head.override.offstaff_tolerance");
        CHECK(std::string(d.override_check.evidence) == "weighted_zncc+grid_gap");
        CHECK(std::string(d.override_check.rescue_kind) == "off_staff_tolerance");
        CHECK(d.override_check.passed);
        CHECK(d.override_check.score == Catch::Approx(0.90));
        CHECK(d.override_check.threshold == Catch::Approx(kOptions.off_staff_min_evidence));
    }
    SECTION("WZNCC 证据不足 / 离谱外线超上限 → 不放宽") {
        headscan::PlacementDecision d =
            headscan::evaluate_head_placement(0.35, 12, 2.0, 0.50, kOptions);
        CHECK_FALSE(d.override_passed);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.reason) == "offstaff_evidence_below_min");
        d = headscan::evaluate_head_placement(0.35, 12, 5.0, 0.90, kOptions);
        CHECK_FALSE(d.override_passed);
        CHECK(std::string(d.reason) == "offstaff_gap_above_max");
    }
    SECTION("override 通过但距离仍超放宽后容差：候选仍拒（trace 由 symbols 标负样例）") {
        const headscan::PlacementDecision d =
            headscan::evaluate_head_placement(0.60, 12, 2.0, 0.90, kOptions);
        CHECK(d.override_passed);
        CHECK_FALSE(d.accepted);
    }
}

TEST_CASE("B1 head decision table: 保留规则 id 与 B6 预算声明同源，旧删规则不再出现",
          "[measure][staff][decision][trace]") {
    // 覆盖全部保留规则的触发路径，收集实际写 trace 的 rule_id。
    std::vector<std::string> emitted;
    headscan::HeadObservation offstaff = solid(0.50, 0.90);
    offstaff.off_staff_position = true;
    for (const headscan::HeadDecision& d :
         {headscan::evaluate_head(solid(0.60, 0.90), kOptions),
          headscan::evaluate_head(offstaff, kOptions),
          headscan::evaluate_head(hollow(Group::kHollowLarge, 0.45), kOptions),
          headscan::evaluate_head(hollow(Group::kHollowSmall, 0.60), kOptions)}) {
        for (const std::string& id : trace_ids(d)) {
            if (!contains(emitted, id.c_str())) {
                emitted.push_back(id);
            }
        }
    }
    headscan::HeadObservation narrow = hollow(Group::kHollowSmall, 0.60);
    narrow.coverage = 0.79;
    for (const std::string& id : trace_ids(headscan::evaluate_head(narrow, kOptions))) {
        if (!contains(emitted, id.c_str())) {
            emitted.push_back(id);
        }
    }
    const headscan::PlacementDecision placement =
        headscan::evaluate_head_placement(0.35, 12, 2.0, 0.90, kOptions);
    REQUIRE(placement.override_passed);
    emitted.push_back(placement.override_check.rule_id);

    std::vector<std::string> budgeted;
    for (const detail::RuleBudgetDeclaration& budget : detail::kRuleBudgetDeclarations) {
        if (std::string(budget.scope) == "head" && budget.rule_id != nullptr) {
            budgeted.push_back(budget.rule_id);
        }
    }
    std::sort(emitted.begin(), emitted.end());
    std::sort(budgeted.begin(), budgeted.end());
    CHECK(emitted == budgeted);
    CHECK(budgeted.size() == 6);
    for (const char* removed :
         {"head.rescue.solid_wzncc", "head.rescue.hollow_wzncc",
          "head.rescue.hollow_geometry_fallback", "head.rescue.hollow_aspect"}) {
        CHECK_FALSE(contains(emitted, removed));
    }
}

TEST_CASE("B1 head decision table: Decision accepted/rejected 与 evidence 语义一致",
          "[measure][staff][decision][evidence]") {
    skeleton::MeasureInput crop;
    crop.index = 4;
    crop.deg = static_cast<float>(kDeg);
    common::Image image;
    image.width = 280;
    image.height = 190;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(image.width) * image.height, 245);
    crop.image = image;
    crop.staff_lines = {60.0f, 80.0f, 100.0f, 120.0f, 140.0f};
    const cv::Mat ink = cv::Mat::zeros(crop.image.height, crop.image.width, CV_32F);
    const staff::NoteGrid grid = staff::build_note_grid(crop.staff_lines, kDeg, crop.image.height);

    auto raw_head = [](int x, int y, bool rescued) {
        headscan::RawNoteHead raw;
        raw.box = common::Rect{x, y, 26, 22};
        raw.cx = static_cast<float>(x) + 13.0f;
        raw.cy = static_cast<float>(y) + 11.0f;
        raw.width_deg = 26.0 / kDeg;
        raw.height_deg = 22.0 / kDeg;
        raw.aspect = raw.width_deg / raw.height_deg;
        raw.circularity = 0.9;
        raw.raw_ncc = 0.6;
        raw.weighted_ncc = 0.9;
        raw.fill_kind = measure::NoteHeadFill::kFilled;
        raw.rescued = rescued;
        return raw;
    };

    // 存活救援候选：Decision accepted → notehead_score 为 accepted evidence。
    measure::StaffSymbols rescued;
    const std::vector<measure::NoteHead> kept = staff::refine_noteheads(
        crop, kDeg, ink, {raw_head(87, 89, true)}, grid, measure::StaffSymbolOptions{}, rescued);
    REQUIRE(kept.size() == 1);
    REQUIRE(rescued.evidence.size() == 1);
    CHECK(rescued.evidence[0].kind == detail::kEvidenceNoteheadScore);
    CHECK(detail::evidence_explains_ink(rescued.evidence[0].kind));

    // 被拒候选：只有 rejected evidence（不进 audit mask），没有 accepted notehead_score。
    measure::StaffSymbols rejected;
    headscan::RawNoteHead weak = raw_head(182, 74, false); // cy=85：距网格位 5px=0.25deg > 线容差
    weak.weighted_ncc = 0.5;
    const std::vector<measure::NoteHead> none = staff::refine_noteheads(
        crop, kDeg, ink, {weak}, grid, measure::StaffSymbolOptions{}, rejected);
    CHECK(none.empty());
    REQUIRE(rejected.evidence.size() == 1);
    CHECK(rejected.evidence[0].kind == detail::kEvidenceNoteheadOffStaff);
    CHECK_FALSE(detail::evidence_explains_ink(rejected.evidence[0].kind));
}
