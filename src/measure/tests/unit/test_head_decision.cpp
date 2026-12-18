// B1：head 符头 OCVDE 决策表单测（不改判定/阈值/JSON 字节）：
// - 具名检查行全部求值（不短路），Decision 产出 accept/extension/reject + rule_id/reason；
// - raw 通过候选不在检查行之外另走分支；
// - 保留规则 id 与 B6 预算声明同源；placement 查表；
// - Decision 的 accepted/rejected 与 evidence accepted/rejected 语义一致（含 dedup 清孤儿证据）。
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
using Ids = std::vector<std::string>;
constexpr double kDeg = 20.0;
constexpr int kCell = 4;

const measure::StaffSymbolOptions::NoteHeads kOptions{};

const headscan::RuleCheck& row(const headscan::HeadDecision& decision, Rule rule) {
    return decision.checks[static_cast<std::size_t>(rule)];
}

bool has_reason(const headscan::HeadDecision& decision, Rule rule, const char* reason) {
    return std::string(row(decision, rule).reason) == reason;
}

Ids trace_ids(const headscan::HeadDecision& decision) {
    Ids ids;
    for (const headscan::RuleCheck& check : decision.checks) {
        if (check.trace) {
            ids.push_back(check.rule_id);
        }
    }
    return ids;
}

headscan::HeadDecision decide(const headscan::HeadObservation& observation) {
    return headscan::evaluate_head(observation, kOptions);
}

void expect_rejected(const headscan::HeadDecision& decision, const char* rule_id,
                     const char* reason = nullptr) {
    CHECK_FALSE(decision.accepted);
    CHECK(std::string(decision.rule_id) == rule_id);
    if (reason != nullptr) {
        CHECK(std::string(decision.reason) == reason);
    }
}

headscan::HeadObservation solid(double raw_ncc, double interior_ink = 0.90) {
    headscan::HeadObservation o;
    o.group = Group::kSolid;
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

void collect_ids(Ids& emitted, const headscan::HeadDecision& decision) {
    for (const std::string& id : trace_ids(decision)) {
        if (std::find(emitted.begin(), emitted.end(), id) == emitted.end()) {
            emitted.push_back(id);
        }
    }
}

} // namespace

TEST_CASE("B1 head decision table: raw 通过/实心内部墨扩展检查", "[measure][staff][decision]") {
    // raw 通过直接 accept；全部具名检查行都执行并留下 rule_id + reason（不短路）。
    const headscan::HeadDecision d = decide(solid(0.80, 0.90));
    CHECK(d.accepted);
    CHECK_FALSE(d.extended);
    CHECK_FALSE(d.hollow);
    CHECK(std::string(d.rule_id) == "head.gate.family_ncc");
    CHECK(std::string(d.reason) == "family_ncc_passed");
    CHECK(trace_ids(d).empty()); // raw 通过候选不写补充检查 trace
    for (const headscan::RuleCheck& check : d.checks) {
        CHECK(std::string(check.rule_id).rfind("head.", 0) == 0);
        CHECK_FALSE(std::string(check.reason).empty());
        CHECK(check.passed);
    }
    // 不适用行记 passed=true + not_applicable（不误报失败；被拒时失败行才是原因）。
    for (const Rule rule :
         {Rule::kSolidInterior, Rule::kHollowCoverageNarrow, Rule::kWholeNoteGeometry}) {
        CHECK(row(d, rule).passed);
        CHECK(has_reason(d, rule, "not_applicable"));
    }
    // 内部实心墨检查通过 → accepted 且 extended。
    const headscan::HeadDecision ext = decide(solid(0.60, 0.90));
    CHECK(ext.accepted);
    CHECK(ext.extended);
    CHECK_FALSE(ext.hollow);
    CHECK(std::string(ext.rule_id) == "head.check.solid_interior");
    CHECK(row(ext, Rule::kSolidInterior).passed);
    CHECK(has_reason(ext, Rule::kSolidInterior, "raw_and_interior_check_passed"));
    CHECK(trace_ids(ext) == Ids{"head.check.solid_interior"});

    // 离谱线弱模板（raw=0.50）无独立放行路径 → 拒，按 solid_interior 归因。
    headscan::HeadDecision weak = decide(solid(0.50, 0.90));
    CHECK_FALSE(weak.accepted);
    CHECK_FALSE(weak.extended);
    CHECK_FALSE(row(weak, Rule::kSolidInterior).passed);
    CHECK(has_reason(weak, Rule::kSolidInterior, "raw_below_interior_check_floor"));
    CHECK(std::string(weak.rule_id) == "head.check.solid_interior");
    CHECK(trace_ids(weak) == Ids{"head.check.solid_interior"});

    // 内部墨不足 → 拒绝并给出原因。
    headscan::HeadDecision low = decide(solid(0.60, 0.50));
    expect_rejected(low, "head.check.solid_interior", "interior_ink_below_threshold");
    CHECK(row(low, Rule::kSolidInterior).trace);
}

TEST_CASE("B1 head decision table: 检查行通过但后置门拒绝（被拒候选有 reason）",
          "[measure][staff][decision]") {
    SECTION("外圈白环不足：规则行仍 passed，Decision 归因 gate") {
        headscan::HeadObservation o = solid(0.60, 0.90);
        o.ring_white_ratio = 0.20; // < 检查白环门 0.30
        const headscan::HeadDecision d = decide(o);
        expect_rejected(d, "head.gate.ring", "ring_gate_failed");
        CHECK(row(d, Rule::kSolidInterior).passed);
        CHECK(row(d, Rule::kSolidInterior).trace);
    }
    SECTION("实心检查横向两侧被墨占（梁端形态）与中心落临时记号豁免区") {
        headscan::HeadObservation o = solid(0.60, 0.90);
        o.ring_side_min = 0.50; // < 0.70
        expect_rejected(decide(o), "head.gate.ring");
        o = solid(0.80, 0.90);
        o.ring_position_ok = false;
        expect_rejected(decide(o), "head.gate.ring");
    }
    SECTION("实心凸包实心度不足") {
        headscan::HeadObservation o = solid(0.80, 0.90);
        o.solid_shape_ok = false;
        expect_rejected(decide(o), "head.gate.solid_shape", "solid_shape_too_thin");
    }
}

TEST_CASE("B1 head decision table: 空心 raw 通过 / 窄带覆盖率 / 洞形状门",
          "[measure][staff][decision]") {
    // 空心 raw 通过：不要求 whole_note_geometry，也不触发检查 trace。
    headscan::HeadDecision d = decide(hollow(Group::kHollowLarge, 0.60));
    CHECK(d.accepted);
    CHECK(d.hollow);
    CHECK_FALSE(d.extended);
    CHECK(std::string(d.rule_id) == "head.gate.family_ncc");
    CHECK(trace_ids(d).empty());
    CHECK(row(d, Rule::kWholeNoteGeometry).passed);
    CHECK(has_reason(d, Rule::kWholeNoteGeometry, "not_required_raw_passed"));

    // 覆盖率 [0.78,0.80) 窄带：干净环洞通过；脏洞形按 coverage gate 拒绝。
    headscan::HeadObservation narrow = hollow(Group::kHollowSmall, 0.60);
    narrow.coverage = 0.79;
    d = decide(narrow);
    CHECK(d.accepted);
    CHECK_FALSE(d.extended); // raw 已过空心族门，不走扩展
    CHECK(std::string(d.rule_id) == "head.gate.family_ncc");
    CHECK(row(d, Rule::kHollowCoverageNarrow).passed);
    CHECK(row(d, Rule::kHollowCoverageNarrow).trace);
    CHECK(has_reason(d, Rule::kHollowCoverageNarrow, "narrow_coverage_check_passed"));

    narrow.hole_stats.aspect = 2.50; // > 2.2：不是干净椭圆环
    d = decide(narrow);
    expect_rejected(d, "head.gate.hollow_coverage", "hole_shape_not_clean");
    CHECK(row(d, Rule::kHollowCoverageNarrow).trace);
    CHECK(has_reason(d, Rule::kHollowCoverageNarrow, "hole_shape_not_clean"));

    headscan::HeadObservation low = hollow(Group::kHollowLarge, 0.60);
    low.coverage = 0.70;
    expect_rejected(decide(low), "head.gate.hollow_coverage", "coverage_below_check_min");

    // 洞面积比例超家族区间 / 洞过于细长。
    headscan::HeadObservation hole = hollow(Group::kHollowLarge, 0.60);
    hole.hole_ratio = 0.10;
    expect_rejected(decide(hole), "head.gate.hollow_hole");
    hole = hollow(Group::kHollowLarge, 0.60);
    hole.hole_stats.aspect = 3.20;
    hole.hole_stats.circularity = 0.40;
    expect_rejected(decide(hole), "head.gate.hollow_hole");
}

TEST_CASE("B1 head decision table: 空心扩展检查只走 whole_note_geometry 几何检查",
          "[measure][staff][decision]") {
    const auto whole = [](double raw_ncc, Group group, double circularity, double measured_width,
                          double centroid_offset) {
        headscan::HeadObservation o = hollow(group, raw_ncc);
        o.measured_width = measured_width;
        o.hole_stats.circularity = circularity;
        o.hole_stats.centroid_offset = centroid_offset;
        o.coverage = 0.924;
        o.hole_ratio = 0.21;
        o.hole_stats.aspect = 1.88;
        return o;
    };
    // 视频全音符环形态：几何检查通过 → accepted 且 extended。
    headscan::HeadDecision d = decide(whole(0.45, Group::kHollowLarge, 0.70, 41, 3.9));
    CHECK(d.accepted);
    CHECK(d.extended);
    CHECK(d.hollow);
    CHECK(std::string(d.rule_id) == "head.check.whole_note_geometry");
    CHECK(std::string(d.reason) == "whole_note_geometry_passed");
    CHECK(row(d, Rule::kWholeNoteGeometry).passed);
    CHECK(trace_ids(d) == Ids{"head.check.whole_note_geometry"});

    // 洞不够圆 → whole_note_geometry 拒绝。
    d = decide(whole(0.45, Group::kHollowLarge, 0.50, 41, 3.9));
    expect_rejected(d, "head.check.whole_note_geometry", "whole_note_geometry_failed");
    CHECK(row(d, Rule::kWholeNoteGeometry).trace);
    CHECK_FALSE(row(d, Rule::kWholeNoteGeometry).passed);

    // 洞心偏移超过 0.1 个头宽（width=20 → 上限 2.0 < 4.0）→ 拒绝。
    expect_rejected(decide(whole(0.45, Group::kHollowLarge, 0.70, 20, 4.0)),
                    "head.check.whole_note_geometry", "whole_note_geometry_failed");

    // 窄符头不再有 1.3px 绝对垫底：width=10 → 纯 0.10×width=1.0；0.9 过、1.1 拒。
    headscan::HeadObservation narrow = whole(0.45, Group::kHollowLarge, 0.70, 10, 0.9);
    narrow.measured_height = 6;
    d = decide(narrow);
    CHECK(d.accepted);
    narrow.hole_stats.centroid_offset = 1.1;
    expect_rejected(decide(narrow), "head.check.whole_note_geometry", "whole_note_geometry_failed");

    // raw 低于空心几何检查入口 0.40 → 族硬门拒绝，无 trace。
    d = decide(whole(0.35, Group::kHollowLarge, 0.70, 41, 3.9));
    expect_rejected(d, "head.gate.family_ncc", "family_ncc_below_gate");
    CHECK(trace_ids(d).empty());

    // HollowSmall 不走 whole-note 几何检查。
    d = decide(whole(0.45, Group::kHollowSmall, 0.70, 41, 3.9));
    expect_rejected(d, "head.check.whole_note_geometry");
    CHECK_FALSE(row(d, Rule::kWholeNoteGeometry).trace);
}

TEST_CASE("B1 head decision table: placement 容差与 off-staff placement 查表",
          "[measure][staff][decision]") {
    // 网格内：不触发 off-staff placement。
    headscan::PlacementDecision d = headscan::evaluate_head_placement(0.15, 0, 0.0, 0.90, kOptions);
    CHECK(d.accepted);
    CHECK_FALSE(d.placement_passed);
    CHECK(d.tolerance_deg == Catch::Approx(kOptions.line_tol_deg));
    CHECK(std::string(d.rule_id) == "head.gate.grid_tolerance");

    // 离谱线 + WZNCC + gap 都过 → 放宽容差并给出 placement 表行。
    d = headscan::evaluate_head_placement(0.35, 12, 2.0, 0.90, kOptions);
    CHECK(d.placement_passed);
    CHECK(d.accepted);
    CHECK(d.tolerance_deg == Catch::Approx(kOptions.off_staff_tol_deg));
    CHECK(std::string(d.rule_id) == "head.placement.offstaff_tolerance");
    CHECK(std::string(d.placement_check.rule_id) == d.rule_id);
    CHECK_FALSE(std::string(d.placement_check.evidence).empty());
    CHECK_FALSE(std::string(d.placement_check.check_kind).empty());
    CHECK(d.placement_check.passed);
    CHECK(d.placement_check.score == Catch::Approx(0.90));
    CHECK(d.placement_check.threshold == Catch::Approx(kOptions.off_staff_min_evidence));

    // WZNCC 证据不足 / 离谱外线超上限 → 不放宽。
    d = headscan::evaluate_head_placement(0.35, 12, 2.0, 0.50, kOptions);
    CHECK_FALSE(d.placement_passed);
    CHECK_FALSE(d.accepted);
    CHECK(std::string(d.reason) == "offstaff_evidence_below_min");
    d = headscan::evaluate_head_placement(0.35, 12, 5.0, 0.90, kOptions);
    CHECK_FALSE(d.placement_passed);
    CHECK(std::string(d.reason) == "offstaff_gap_above_max");

    // placement 通过但距离仍超放宽后容差：候选仍拒（trace 由 symbols 标负样例）。
    d = headscan::evaluate_head_placement(0.60, 12, 2.0, 0.90, kOptions);
    CHECK(d.placement_passed);
    CHECK_FALSE(d.accepted);
}

TEST_CASE("B1 head decision table: 保留规则 id 与 B6 预算声明同源",
          "[measure][staff][decision][trace]") {
    // 覆盖全部保留规则的触发路径，收集实际写 trace 的 rule_id。
    Ids emitted;
    collect_ids(emitted, decide(solid(0.60, 0.90)));
    collect_ids(emitted, decide(hollow(Group::kHollowLarge, 0.45)));
    collect_ids(emitted, decide(hollow(Group::kHollowSmall, 0.60)));
    headscan::HeadObservation narrow = hollow(Group::kHollowSmall, 0.60);
    narrow.coverage = 0.79;
    collect_ids(emitted, decide(narrow));
    const headscan::PlacementDecision placement =
        headscan::evaluate_head_placement(0.35, 12, 2.0, 0.90, kOptions);
    REQUIRE(placement.placement_passed);
    emitted.push_back(placement.placement_check.rule_id);

    Ids budgeted;
    for (const detail::RuleBudgetDeclaration& budget : detail::kRuleBudgetDeclarations) {
        if (std::string(budget.scope) == "head" && budget.rule_id != nullptr) {
            budgeted.push_back(budget.rule_id);
        }
    }
    std::sort(emitted.begin(), emitted.end());
    std::sort(budgeted.begin(), budgeted.end());
    CHECK(emitted == budgeted);
    CHECK(budgeted.size() == 4);
}

TEST_CASE("B1 head decision table: Decision accepted/rejected 与 evidence 语义一致",
          "[measure][staff][decision][evidence]") {
    skeleton::MeasureInput crop;
    crop.index = kCell;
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

    auto raw_head = [](int x, int y, int w, int h, bool extended, double circularity = 0.9) {
        headscan::RawNoteHead raw;
        raw.box = common::Rect{x, y, w, h};
        raw.cx = static_cast<float>(x) + w / 2.0f;
        raw.cy = static_cast<float>(y) + h / 2.0f;
        raw.width_deg = w / kDeg;
        raw.height_deg = h / kDeg;
        raw.aspect =
            std::max(raw.width_deg, raw.height_deg) / std::min(raw.width_deg, raw.height_deg);
        raw.circularity = circularity;
        raw.raw_ncc = 0.6;
        raw.weighted_ncc = 0.9;
        raw.fill_kind = measure::NoteHeadFill::kFilled;
        raw.extended = extended;
        return raw;
    };

    // 存活的扩展候选：Decision accepted → notehead_score 为 accepted evidence。
    measure::StaffSymbols extended_symbols;
    const std::vector<measure::NoteHead> kept =
        staff::refine_noteheads(crop, kDeg, ink, {raw_head(87, 89, 26, 22, true)}, grid,
                                measure::StaffSymbolOptions{}, extended_symbols);
    REQUIRE(kept.size() == 1);
    REQUIRE(extended_symbols.evidence.size() == 1);
    CHECK(extended_symbols.evidence[0].kind == detail::kEvidenceNoteheadScore);
    CHECK(detail::evidence_explains_ink(extended_symbols.evidence[0].kind));

    // 被拒候选：只有 rejected evidence（不进 audit mask），没有 accepted notehead_score。
    measure::StaffSymbols rejected;
    headscan::RawNoteHead weak =
        raw_head(182, 74, 26, 22, false); // cy=85：距网格位 5px=0.25deg > 线容差
    weak.weighted_ncc = 0.5;
    const std::vector<measure::NoteHead> none = staff::refine_noteheads(
        crop, kDeg, ink, {weak}, grid, measure::StaffSymbolOptions{}, rejected);
    CHECK(none.empty());
    REQUIRE(rejected.evidence.size() == 1);
    CHECK(rejected.evidence[0].kind == detail::kEvidenceNoteheadOffStaff);
    CHECK_FALSE(detail::evidence_explains_ink(rejected.evidence[0].kind));

    // 去重淘汰的扩展候选：低分者被 dedup 淘汰，其 notehead_score 不进 accepted evidence。
    staff::NoteGrid single;
    single.y = {100.0f};
    single.steps = {0};
    measure::StaffSymbols deduped;
    headscan::RawNoteHead low = raw_head(39, 95, 10, 10, true, 0.4);
    low.cx = 45.0f; // 与 raw_head(40) 同中心；dedup 按同位置淘汰低分候选。
    const std::vector<measure::NoteHead> one =
        staff::refine_noteheads(crop, kDeg, ink, {raw_head(40, 95, 10, 10, true, 0.9), low}, single,
                                measure::StaffSymbolOptions{}, deduped);
    REQUIRE(one.size() == 1);
    REQUIRE(deduped.evidence.size() == 1);
    CHECK(deduped.evidence[0].kind == detail::kEvidenceNoteheadScore);
    CHECK(deduped.evidence[0].box.x == 40);
}
