// B1：head 符头 OCVDE 决策表单测（不改判定/阈值/JSON 字节）：
// - 具名检查行全部求值（不短路），Decision 产出 accept/extension/reject + rule_id/reason；
// - raw 通过候选不在检查行之外另走分支；
// - placement 查表；
// - Decision 的 accepted/rejected 与 evidence accepted/rejected 语义一致（含 dedup 清孤儿证据）。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../staff/head/internal.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace headscan = aiaomr::measure::detail::headscan;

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
    o.interior_ink = interior_ink;
    o.solid_shape_ok = true;
    o.ring_position_ok = true;
    o.ring_white_ratio = 0.90;
    o.ring_side_min = 0.90;
    o.ring_side_max = 0.90;
    return o;
}

headscan::HeadObservation hollow(Group group, double raw_ncc) {
    headscan::HeadObservation o;
    o.group = group;
    o.hollow_family = true;
    o.raw_ncc = raw_ncc;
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
    o.ring_side_max = 0.90;
    return o;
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
        o.ring_side_min = 0.52; // yuai M44 梁端：左右 0.67/0.52，两侧都 < 0.70
        o.ring_side_max = 0.67;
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

    // 覆盖率 [0.68,0.70) 窄带：干净环洞通过；脏洞形按 coverage gate 拒绝。
    headscan::HeadObservation narrow = hollow(Group::kHollowSmall, 0.60);
    narrow.coverage = 0.69;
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
    low.coverage = 0.60;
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

TEST_CASE("head solid_enough: 空/低墨 frame 椭圆拒绝、实心通过", "[measure][staff][decision]") {
    const headscan::HeadFrame frame{1.32f, 0.84f, -35.0f};
    const cv::Rect rect(0, 0, 27, 21);
    const cv::Mat empty = cv::Mat::zeros(rect.size(), CV_8U);
    CHECK_FALSE(headscan::solid_enough(empty, rect, frame, kDeg));
    cv::Mat low = cv::Mat::zeros(rect.size(), CV_8U);
    low.at<uint8_t>(10, 13) = 255; // 低墨：无面积 >1 的轮廓
    CHECK_FALSE(headscan::solid_enough(low, rect, frame, kDeg));
    cv::Mat solid = cv::Mat::zeros(rect.size(), CV_8U);
    for (int y = 3; y < 18; ++y) {
        for (int x = 4; x < 23; ++x) {
            solid.at<uint8_t>(y, x) = 255;
        }
    }
    CHECK(headscan::solid_enough(solid, rect, frame, kDeg));
}

TEST_CASE("B1 head decision table: 和弦成员只放宽 solid_extended 横向侧白门",
          "[measure][staff][decision]") {
    // M21 形态：raw .62 / interior .98 / shape ok / 豁免后 ring .68，两侧白 max=.69<.70。
    headscan::HeadObservation o = solid(0.62, 0.98);
    o.ring_white_ratio = 0.68;
    o.ring_side_min = 0.33;
    o.ring_side_max = 0.69;
    expect_rejected(decide(o), "head.gate.ring", "ring_gate_failed"); // 独立/无夹心符头仍拒
    o.chord_member = true;
    const headscan::HeadDecision member = decide(o);
    CHECK(member.accepted);
    CHECK(member.extended);
    CHECK(std::string(member.rule_id) == "head.check.solid_interior");
    CHECK(trace_ids(member) == Ids{"head.check.solid_interior"});
    // 二音重叠（chord_overlap）：只放宽 solid_extended 横向侧白门到 0.50，不做整门豁免。
    headscan::HeadObservation overlap = solid(0.62, 0.98);
    overlap.ring_white_ratio = 0.68;
    overlap.ring_side_min = 0.33;
    overlap.ring_side_max = 0.69;
    overlap.chord_overlap = true;
    const headscan::HeadDecision relaxed = decide(overlap);
    CHECK(relaxed.accepted);
    CHECK(relaxed.extended);
    overlap.ring_side_max = 0.45; // < 0.50：放宽也不放行
    expect_rejected(decide(overlap), "head.gate.ring", "ring_gate_failed");
    // 和弦身份不放宽 raw .55 / interior .85 / ring .30 / shape：任一不足仍拒（含梁端/黑块）。
    headscan::HeadObservation weak = o;
    weak.raw_ncc = 0.50;
    expect_rejected(decide(weak), "head.check.solid_interior", "raw_below_interior_check_floor");
    weak = o;
    weak.interior_ink = 0.50;
    expect_rejected(decide(weak), "head.check.solid_interior", "interior_ink_below_threshold");
    weak = o;
    weak.ring_white_ratio = 0.20;
    expect_rejected(decide(weak), "head.gate.ring", "ring_gate_failed");
    weak = o;
    weak.solid_shape_ok = false;
    expect_rejected(decide(weak), "head.gate.solid_shape", "solid_shape_too_thin");
}
