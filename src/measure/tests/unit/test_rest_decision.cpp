// B1：rest 决策表/证据统一入口单测（不改阈值/判定，不写大段快照）：
// - 结构法具名 guard 的 rule/evidence/kind 映射与 content_box_missing 诊断；
// - 模板合并 guard（替换/阻断/钩组压制）与整小节回退；
// - 保留 trace 规则元数据与 B6 预算声明同源，B6-2 已删规则不再出现。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

#include "../../evidence/trace_json.hpp"
#include "../../staff/rest/rest_decision.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace rest = aiaomr::measure::detail::rest;
namespace detail = aiaomr::measure::detail;

namespace {

rest::Features rect_features() {
    rest::Features f;
    f.box = common::Rect{40, 80, 20, 8};
    f.width_deg = 1.0;
    f.height_deg = 0.4;
    f.area_deg2 = 0.3;
    f.fill = 0.95;
    f.aspect = 2.0;
    f.hooks = 0;
    f.top_line = 1;
    f.bottom_line = 3;
    f.line_index = 2;
    return f;
}

rest::RestGlyphContext content_context() {
    rest::RestGlyphContext c;
    c.has_content_box = true;
    c.content_width_deg = 10.0;
    return c;
}

measure::StaffRest rest_at(measure::RestKind kind, int x, int y, int w, int h) {
    measure::StaffRest rest;
    rest.kind = kind;
    rest.box = common::Rect{x, y, w, h};
    return rest;
}

bool contains(const std::vector<std::string>& values, const char* needle) {
    return std::find(values.begin(), values.end(), needle) != values.end();
}

} // namespace

TEST_CASE("B1 rest decision: 结构法 guard 顺序与证据映射", "[measure][staff][rest][decision]") {
    const measure::RestThresholds thresholds;
    SECTION("符头/符干重叠 → near_note，优先于 timesig/multi") {
        rest::Features f = rect_features();
        f.width_deg = 6.0;
        rest::RestGlyphContext c = content_context();
        c.near_note = true;
        c.timesig_glyph = true;
        const rest::RestGlyphDecision d = rest::evaluate_rest_glyph(f, c, thresholds);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "rest.gate.near_note");
        CHECK(std::string(d.reason) == "rest_near_note");
        CHECK(std::string(d.evidence_kind) == "rest_near_note");
        CHECK(std::string(d.evidence_label) == "rest_near_note");
        CHECK_FALSE(d.content_box_missing);
    }
    SECTION("拍号排除区 → timesig_glyph") {
        rest::Features f = rect_features();
        rest::RestGlyphContext c = content_context();
        c.timesig_glyph = true;
        const rest::RestGlyphDecision d = rest::evaluate_rest_glyph(f, c, thresholds);
        CHECK(std::string(d.rule_id) == "rest.gate.timesig_glyph");
        CHECK(std::string(d.reason) == "timesig_glyph");
        CHECK(std::string(d.evidence_kind) == "rest_timesig_glyph");
        CHECK(std::string(d.evidence_label) == "timesig_glyph");
    }
    SECTION("多小节条门按内容宽；缺内容框记 content_box_missing 但不拦常规门") {
        rest::Features f = rect_features();
        f.width_deg = 6.0;
        rest::RestGlyphContext c = content_context();
        rest::RestGlyphDecision d = rest::evaluate_rest_glyph(f, c, thresholds);
        CHECK(std::string(d.rule_id) == "rest.gate.multi_rest_bar");
        CHECK(std::string(d.evidence_kind) == "multi_rest_bar");
        CHECK_FALSE(d.content_box_missing);

        c.has_content_box = false;
        d = rest::evaluate_rest_glyph(f, c, thresholds);
        CHECK(std::string(d.rule_id) == "rest.gate.size");
        CHECK(d.content_box_missing);
        CHECK(std::string(d.evidence_kind) == "rest_shape_unknown");
        CHECK(std::string(d.evidence_label) == "size_gate");
    }
    SECTION("附点/噪点静默拒绝（不写 evidence）") {
        rest::Features f = rect_features();
        f.width_deg = 0.1;
        f.height_deg = 0.1;
        const rest::RestGlyphDecision d =
            rest::evaluate_rest_glyph(f, content_context(), thresholds);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "rest.gate.dot_noise");
        CHECK(std::string(d.evidence_kind).empty());
        CHECK_FALSE(d.content_box_missing);
    }
    SECTION("TAB 重叠 → rest_tab_overlap") {
        rest::Features f = rect_features();
        rest::RestGlyphContext c = content_context();
        c.tab_clear = false;
        const rest::RestGlyphDecision d = rest::evaluate_rest_glyph(f, c, thresholds);
        CHECK(std::string(d.rule_id) == "rest.gate.tab_clear");
        CHECK(std::string(d.evidence_kind) == "rest_tab_overlap");
        CHECK(std::string(d.evidence_label) == "rest_tab_overlap");
    }
    SECTION("全/二形态、形状未知与类型签名") {
        rest::Features f = rect_features();
        f.anchor = rest::Features::Anchor::kHang;
        rest::RestGlyphDecision d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        CHECK(d.accepted);
        CHECK(d.kind == measure::RestKind::kWhole);
        CHECK(d.anchor_line == 1);
        CHECK(std::string(d.rule_id) == "rest.gate.accepted");

        f.anchor = rest::Features::Anchor::kSit;
        f.bottom_line = 2;
        d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        CHECK(d.accepted);
        CHECK(d.kind == measure::RestKind::kHalf);
        CHECK(d.anchor_line == 2);

        f.anchor = rest::Features::Anchor::kNone;
        d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "rest.gate.shape");
        CHECK(std::string(d.evidence_kind) == "rest_shape_unknown");
        CHECK(std::string(d.evidence_label) == "rest_shape_unknown");

        f.anchor = rest::Features::Anchor::kHang;
        f.area_deg2 = 2.0; // > whole area_max 0.95 → 类型签名失败
        d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        CHECK_FALSE(d.accepted);
        CHECK(std::string(d.rule_id) == "rest.gate.type_signature");
        CHECK(std::string(d.evidence_kind) == "rest_shape_unknown");
        CHECK(std::string(d.evidence_label) == "type_signature");
    }
}

TEST_CASE("B1 rest decision: 模板合并 guard（替换/阻断）与钩组压制",
          "[measure][staff][rest][decision]") {
    SECTION("已有全休止与模板四分重叠 >=0.25 → 阻断，不重复添加") {
        const std::vector<measure::StaffRest> existing{
            rest_at(measure::RestKind::kWhole, 10, 10, 30, 12)};
        const measure::StaffRest hit = rest_at(measure::RestKind::kQuarter, 12, 11, 20, 40);
        const rest::TemplateMergeDecision d = rest::evaluate_template_merge(hit, existing);
        CHECK_FALSE(d.keep);
        CHECK(d.replace.empty());
    }
    SECTION("同类型同位置 → 替换（keep + 仅删该下标）") {
        const std::vector<measure::StaffRest> existing{
            rest_at(measure::RestKind::kQuarter, 10, 10, 20, 40),
            rest_at(measure::RestKind::kWhole, 100, 10, 30, 12)};
        const measure::StaffRest hit = rest_at(measure::RestKind::kQuarter, 12, 11, 20, 40);
        const rest::TemplateMergeDecision d = rest::evaluate_template_merge(hit, existing);
        CHECK(d.keep);
        REQUIRE(d.replace.size() == 1);
        CHECK(d.replace[0] == 0);
    }
    SECTION("无重叠 → keep") {
        const std::vector<measure::StaffRest> existing{
            rest_at(measure::RestKind::kWhole, 10, 10, 30, 12)};
        const measure::StaffRest hit = rest_at(measure::RestKind::kQuarter, 100, 10, 20, 40);
        const rest::TemplateMergeDecision d = rest::evaluate_template_merge(hit, existing);
        CHECK(d.keep);
        CHECK(d.replace.empty());
    }
    SECTION("16/32 钩组压制 quarter/eighth 命中") {
        const std::vector<common::Rect> multi{{10, 10, 20, 40}};
        CHECK(rest::template_suppressed_by_multi_group(common::Rect{10, 20, 10, 10}, multi));
        CHECK_FALSE(rest::template_suppressed_by_multi_group(common::Rect{40, 20, 10, 10}, multi));
        CHECK_FALSE(rest::template_suppressed_by_multi_group(common::Rect{0, 0, 5, 5}, {}));
    }
}

TEST_CASE("B1 rest decision: 整小节休止居中/独一/回退", "[measure][staff][rest][decision]") {
    SECTION("全休止、TAB 可用且无内容、居中且独一 → full_bar") {
        const rest::FullBarDecision d =
            rest::evaluate_full_bar(measure::RestKind::kWhole, common::Rect{90, 80, 20, 8}, true,
                                    false, 200, 1, common::Rect{50, 0, 100, 150});
        CHECK(d.full_bar);
        CHECK_FALSE(d.fallback_evidence);
    }
    SECTION("不居中 / 非独一 / TAB 有内容 / 非全休止 → 都不是 full_bar") {
        const common::Rect box{90, 80, 20, 8};
        const common::Rect content{50, 0, 100, 150};
        CHECK_FALSE(rest::evaluate_full_bar(measure::RestKind::kWhole, common::Rect{10, 80, 20, 8},
                                            true, false, 200, 1, content)
                        .full_bar);
        CHECK_FALSE(
            rest::evaluate_full_bar(measure::RestKind::kWhole, box, true, false, 200, 2, content)
                .full_bar);
        CHECK_FALSE(
            rest::evaluate_full_bar(measure::RestKind::kWhole, box, true, true, 200, 1, content)
                .full_bar);
        CHECK_FALSE(
            rest::evaluate_full_bar(measure::RestKind::kHalf, box, true, false, 200, 1, content)
                .full_bar);
        CHECK_FALSE(
            rest::evaluate_full_bar(measure::RestKind::kWhole, box, false, false, 200, 1, content)
                .full_bar);
    }
    SECTION("缺内容框 → 回退裁片中心并记 fallback 诊断证据") {
        const rest::FullBarDecision centered = rest::evaluate_full_bar(
            measure::RestKind::kWhole, common::Rect{90, 80, 20, 8}, true, false, 200, 1, {});
        CHECK(centered.full_bar);
        CHECK(centered.fallback_evidence);
        const rest::FullBarDecision off = rest::evaluate_full_bar(
            measure::RestKind::kWhole, common::Rect{0, 80, 20, 8}, true, false, 200, 1, {});
        CHECK_FALSE(off.full_bar);
        CHECK(off.fallback_evidence);
    }
}

TEST_CASE("B1 rest decision: 保留 trace 规则与 B6 预算同源，旧删规则不再出现",
          "[measure][staff][rest][decision][trace]") {
    std::vector<std::string> rule_ids;
    for (const rest::RestRuleRow& row : rest::kRestRuleRows) {
        rule_ids.emplace_back(row.rule_id);
    }
    std::sort(rule_ids.begin(), rule_ids.end());
    std::vector<std::string> budgeted;
    for (const detail::RuleBudgetDeclaration& budget : detail::kRuleBudgetDeclarations) {
        if (std::string(budget.scope) == "rest") {
            budgeted.emplace_back(budget.rule_id);
        }
    }
    std::sort(budgeted.begin(), budgeted.end());
    CHECK(rule_ids == budgeted);
    REQUIRE(rule_ids.size() == 2);
    CHECK(contains(rule_ids, "rest.override.tab_unavailable"));
    CHECK(contains(rule_ids, "rest.template.extra_hook_gate"));
    for (const char* removed :
         {"rest.rescue.template_wzncc", "rest.template.multi_suppressed", "rest.template.replace",
          "rest.template.blocked", "rest.override.multi_rest_gate_skipped",
          "rest.override.full_bar_fallback"}) {
        CHECK_FALSE(contains(rule_ids, removed));
    }

    SECTION("extra_hook_gate trace 元数据/字段与旧 trace 一致") {
        const common::Rect box{11, 22, 13, 14};
        const measure::DecisionTrace t = rest::rest_trace(
            rest::RestRule::kExtraHookGate, 0.8125, true, false, "extra_hook_gate_passed", 7, &box);
        CHECK(t.rule_id == "rest.template.extra_hook_gate");
        CHECK(t.rule == "16th/32nd extra hook: accepts_hook gate (coverage>=0.90, precision>=0.66, "
                        "score>=0.80)");
        CHECK(t.scope == "rest");
        CHECK(t.target == "rest.multi_hook");
        CHECK(t.evidence == "shape_score_hook_gate");
        CHECK(t.rescue_kind == "hook_gate");
        CHECK(t.score == Catch::Approx(0.8125));
        CHECK(t.threshold == Catch::Approx(0.80));
        CHECK(t.passed);
        CHECK_FALSE(t.accepted); // 由 merge 按最终保留回填
        CHECK(t.reason == "extra_hook_gate_passed");
        CHECK(t.cell == 7);
        CHECK(t.page == -1);
        REQUIRE(t.box.has_value());
        CHECK(t.box->x == 11);
        CHECK(t.box->y == 22);
        CHECK(t.box->width == 13);
        CHECK(t.box->height == 14);
    }
    SECTION("TAB 不可用 override 仅 tab_available=false 时产出，accepted 按是否有休止") {
        CHECK_FALSE(rest::evaluate_tab_unavailable(true, 0, 3).has_value());
        const auto with_rest = rest::evaluate_tab_unavailable(false, 2, 3);
        REQUIRE(with_rest.has_value());
        CHECK(with_rest->rule_id == "rest.override.tab_unavailable");
        CHECK(with_rest->scope == "rest");
        CHECK(with_rest->target == "rest.glyph");
        CHECK(with_rest->evidence == "tab_abstain");
        CHECK(with_rest->rescue_kind == "override_tab_unavailable");
        CHECK(with_rest->score == Catch::Approx(0.0));
        CHECK(with_rest->threshold == Catch::Approx(0.0));
        CHECK(with_rest->passed);
        CHECK(with_rest->accepted);
        CHECK(with_rest->reason == "tab_abstain_drop_tab_clear");
        CHECK(with_rest->cell == 3);
        CHECK(with_rest->page == -1);
        CHECK_FALSE(with_rest->box.has_value());

        const auto no_rest = rest::evaluate_tab_unavailable(false, 0, 5);
        REQUIRE(no_rest.has_value());
        CHECK_FALSE(no_rest->accepted);
        CHECK(no_rest->reason == "tab_abstain_no_rest_output");
    }
}
