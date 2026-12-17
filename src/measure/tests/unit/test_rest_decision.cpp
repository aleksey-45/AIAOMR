// B1：rest 决策表/证据统一入口单测（不改阈值/判定，不写大段快照）：
// - 结构法具名 guard 的 rule/evidence/kind 映射与 content_box_missing 诊断；
// - 模板合并 guard（替换/阻断/钩组压制）与整小节回退；
// - 保留 trace 规则元数据与 B6 预算声明同源；
// - 多小节条内容宽 e2e（原 test_multi_row_keep）。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../evidence/trace_json.hpp"
#include "../../staff/rest/rest_decision.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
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

bool has_rest_evidence(const measure::RestData& data, const std::string& kind,
                       const std::string& label) {
    for (const measure::Evidence& evidence : data.evidence) {
        if (evidence.kind == kind && (label.empty() || evidence.label == label)) {
            return true;
        }
    }
    return false;
}

void expect_reject(const rest::RestGlyphDecision& d, const char* rule, const char* reason,
                   const char* kind, const char* label) {
    CHECK_FALSE(d.accepted);
    CHECK(std::string(d.rule_id) == rule);
    CHECK(std::string(d.reason) == reason);
    CHECK(std::string(d.evidence_kind) == kind);
    CHECK(std::string(d.evidence_label) == label);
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
        expect_reject(d, "rest.gate.near_note", "rest_near_note", "rest_near_note",
                      "rest_near_note");
        CHECK_FALSE(d.content_box_missing);
    }
    SECTION("拍号排除区 → timesig_glyph") {
        rest::RestGlyphContext c = content_context();
        c.timesig_glyph = true;
        expect_reject(rest::evaluate_rest_glyph(rect_features(), c, thresholds),
                      "rest.gate.timesig_glyph", "timesig_glyph", "rest_timesig_glyph",
                      "timesig_glyph");
    }
    SECTION("多小节条门按内容宽；缺内容框记 content_box_missing 但不拦常规门") {
        rest::Features f = rect_features();
        f.width_deg = 6.0;
        rest::RestGlyphContext c = content_context();
        rest::RestGlyphDecision d = rest::evaluate_rest_glyph(f, c, thresholds);
        expect_reject(d, "rest.gate.multi_rest_bar", "multi_rest_bar", "multi_rest_bar",
                      "multi_rest_bar");
        CHECK_FALSE(d.content_box_missing);

        c.has_content_box = false;
        d = rest::evaluate_rest_glyph(f, c, thresholds);
        expect_reject(d, "rest.gate.size", "size_gate", "rest_shape_unknown", "size_gate");
        CHECK(d.content_box_missing);
    }
    SECTION("附点/噪点静默拒绝（不写 evidence）") {
        rest::Features f = rect_features();
        f.width_deg = 0.1;
        f.height_deg = 0.1;
        const rest::RestGlyphDecision d =
            rest::evaluate_rest_glyph(f, content_context(), thresholds);
        expect_reject(d, "rest.gate.dot_noise", "rest.gate.dot_noise", "", "");
        CHECK_FALSE(d.content_box_missing);
    }
    SECTION("TAB 重叠 → rest_tab_overlap") {
        rest::RestGlyphContext c = content_context();
        c.tab_clear = false;
        expect_reject(rest::evaluate_rest_glyph(rect_features(), c, thresholds),
                      "rest.gate.tab_clear", "rest_tab_overlap", "rest_tab_overlap",
                      "rest_tab_overlap");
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
        expect_reject(d, "rest.gate.shape", "rest_shape_unknown", "rest_shape_unknown",
                      "rest_shape_unknown");

        f.anchor = rest::Features::Anchor::kHang;
        f.area_deg2 = 2.0; // > whole area_max 0.95 → 类型签名失败
        d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        expect_reject(d, "rest.gate.type_signature", "type_signature", "rest_shape_unknown",
                      "type_signature");
    }
}

TEST_CASE("B1 rest decision: 模板合并 guard（替换/阻断）与钩组压制",
          "[measure][staff][rest][decision]") {
    SECTION("已有全休止与模板四分重叠 >=0.25 → 阻断，不重复添加") {
        const std::vector<measure::StaffRest> existing{
            rest_at(measure::RestKind::kWhole, 10, 10, 30, 12)};
        const rest::TemplateMergeDecision d = rest::evaluate_template_merge(
            rest_at(measure::RestKind::kQuarter, 12, 11, 20, 40), existing);
        CHECK_FALSE(d.keep);
        CHECK(d.replace.empty());
    }
    SECTION("同类型同位置 → 替换（keep + 仅删该下标）") {
        const std::vector<measure::StaffRest> existing{
            rest_at(measure::RestKind::kQuarter, 10, 10, 20, 40),
            rest_at(measure::RestKind::kWhole, 100, 10, 30, 12)};
        const rest::TemplateMergeDecision d = rest::evaluate_template_merge(
            rest_at(measure::RestKind::kQuarter, 12, 11, 20, 40), existing);
        CHECK(d.keep);
        REQUIRE(d.replace.size() == 1);
        CHECK(d.replace[0] == 0);
    }
    SECTION("无重叠 → keep") {
        const std::vector<measure::StaffRest> existing{
            rest_at(measure::RestKind::kWhole, 10, 10, 30, 12)};
        const rest::TemplateMergeDecision d = rest::evaluate_template_merge(
            rest_at(measure::RestKind::kQuarter, 100, 10, 20, 40), existing);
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
    const common::Rect box{90, 80, 20, 8};
    const common::Rect content{50, 0, 100, 150};
    SECTION("全休止、TAB 可用且无内容、居中且独一 → full_bar") {
        const rest::FullBarDecision d =
            rest::evaluate_full_bar(measure::RestKind::kWhole, box, true, false, 200, 1, content);
        CHECK(d.full_bar);
        CHECK_FALSE(d.fallback_evidence);
    }
    SECTION("不居中 / 非独一 / TAB 有内容 / 非全休止 / TAB 不可用 → 都不是 full_bar") {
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
        const rest::FullBarDecision centered =
            rest::evaluate_full_bar(measure::RestKind::kWhole, box, true, false, 200, 1, {});
        CHECK(centered.full_bar);
        CHECK(centered.fallback_evidence);
        const rest::FullBarDecision off = rest::evaluate_full_bar(
            measure::RestKind::kWhole, common::Rect{0, 80, 20, 8}, true, false, 200, 1, {});
        CHECK_FALSE(off.full_bar);
        CHECK(off.fallback_evidence);
    }
}

TEST_CASE("B1 rest decision: 保留 trace 规则与 B6 预算同源",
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
    CHECK(std::find(rule_ids.begin(), rule_ids.end(), "rest.check.tab_unavailable") !=
          rule_ids.end());
    CHECK(std::find(rule_ids.begin(), rule_ids.end(), "rest.template.extra_hook_gate") !=
          rule_ids.end());

    SECTION("extra_hook_gate trace 元数据/字段与旧 trace 一致") {
        const common::Rect box{11, 22, 13, 14};
        const measure::DecisionTrace t = rest::rest_trace(
            rest::RestRule::kExtraHookGate, 0.8125, true, false, "extra_hook_gate_passed", 7, &box);
        CHECK(t.rule_id == "rest.template.extra_hook_gate");
        CHECK(t.scope == "rest");
        CHECK(t.check_kind == "hook_gate");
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
    SECTION("TAB 不可用检查仅 tab_available=false 时产出，accepted 按是否有休止") {
        CHECK_FALSE(rest::evaluate_tab_unavailable(true, 0, 3).has_value());
        const auto with_rest = rest::evaluate_tab_unavailable(false, 2, 3);
        REQUIRE(with_rest.has_value());
        CHECK(with_rest->rule_id == "rest.check.tab_unavailable");
        CHECK(with_rest->scope == "rest");
        CHECK(with_rest->target == "rest.glyph");
        CHECK(with_rest->evidence == "tab_abstain");
        CHECK(with_rest->check_kind == "tab_abstain");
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

namespace {

// 小型合成掩膜只验证多小节条几何门（不是页面样本）：600x200 灰底 + 5 条谱线 + 一条
// 斜向细长条（每行墨宽远小于半图，绕开 find_components 的整行谱线擦除）。
skeleton::MeasureInput make_multi_bar_crop(int bar_x0, int bar_x1, bool with_content_box) {
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = 20.0f;
    common::Image& image = crop.image;
    image.width = 600, image.height = 200, image.channels = 1;
    image.pixels.assign(600 * 200, 245);
    const auto plot = [&image](int x, int y) {
        if (x >= 0 && x < image.width && y >= 0 && y < image.height) {
            image.row(y)[x] = 30;
        }
    };
    for (int line = 0; line < 5; ++line) {
        for (int x = 0; x < 600; ++x) {
            plot(x, 60 + line * 20);
        }
    }
    const int span = std::max(1, bar_x1 - bar_x0);
    for (int x = bar_x0; x <= bar_x1; ++x) {
        const int y = 88 + (x - bar_x0) * 6 / span;
        plot(x, y), plot(x, y + 1), plot(x, y + 2);
    }
    crop.staff_lines = {60.0f, 80.0f, 100.0f, 120.0f, 140.0f};
    if (with_content_box) {
        crop.staff_local_box = common::Rect{0, 0, 300, 200};
    }
    return crop;
}

} // namespace

TEST_CASE("rest multi-bar: 多小节条门按 staff_local_box 内容宽，缺框不猜页宽",
          "[measure][rest][multirest]") {
    struct Case {
        const char* name;
        int bar_x0;
        int bar_x1;
        bool with_content_box;
        bool multi_rest_bar;
        bool content_box_missing;
        bool size_gate;
    };
    const Case cases[] = {
        // 内容框宽 300px：200px 条=10deg >= 0.5*15deg；旧门用整格 600px 会漏成 size_gate。
        {"内容框宽 300px：200px 条=10deg → multi_rest_bar", 50, 249, true, true, false, false},
        {"同一内容框下 100px 条=5deg < 7.5deg → 不走多小节条门", 50, 149, true, false, false, true},
        // 320px 条=16deg >= 旧整格门 15deg；缺框时必须跳过而不是按整格/页宽放行。
        {"缺内容框：不拿 600px 整格宽判多小节条，记 evidence 并走常规门控", 50, 369, false, false,
         true, true},
    };
    for (const Case& c : cases) {
        INFO(c.name);
        measure::MeasureData tab;
        const auto read =
            measure::read_rests(make_multi_bar_crop(c.bar_x0, c.bar_x1, c.with_content_box), tab,
                                measure::RestOptions{}, nullptr);
        REQUIRE(read);
        CHECK(read.value().rests.empty());
        if (c.multi_rest_bar) {
            CHECK(has_rest_evidence(read.value(), "multi_rest_bar", "multi_rest_bar"));
        } else {
            CHECK_FALSE(has_rest_evidence(read.value(), "multi_rest_bar", ""));
        }
        CHECK(has_rest_evidence(read.value(), "rest_content_box_missing",
                                "multi_rest_bar_threshold_skipped") == c.content_box_missing);
        CHECK(has_rest_evidence(read.value(), "rest_shape_unknown", "size_gate") == c.size_gate);
    }
}

TEST_CASE("B1 rest decision: 模板候选按 confidence 降序合并（高分 quarter 胜出；同分/无重叠不变）",
          "[measure][staff][rest][decision]") {
    SECTION("高分 quarter 先入列，低分 8th 因异类型重叠被阻断（hanabi m2×0.70 cell44）") {
        // 真实候选：8th 误配 x=220 score=0.880463；quarter 真命中 x=222 score=0.970128。
        // 旧 x 顺序让 8th 先入列并把 quarter 阻断；按 score 降序后 quarter 先入列、8th 被阻断。
        std::vector<rest::TemplatedRest> hits(2);
        hits[0].rest = rest_at(measure::RestKind::kEighth, 220, 38, 12, 20);
        hits[0].rest.confidence = 0.880463;
        hits[1].rest = rest_at(measure::RestKind::kQuarter, 222, 24, 13, 36);
        hits[1].rest.confidence = 0.970128;
        rest::order_template_candidates(hits);
        REQUIRE(hits.size() == 2);
        CHECK(hits[0].rest.kind == measure::RestKind::kQuarter);
        CHECK(hits[1].rest.kind == measure::RestKind::kEighth);

        std::vector<measure::StaffRest> rests;
        rest::merge_template_candidates(rests, hits, nullptr);
        REQUIRE(rests.size() == 1);
        CHECK(rests[0].kind == measure::RestKind::kQuarter);
        CHECK(rests[0].box.x == 222);
        CHECK(rests[0].box.y == 24);
    }
    SECTION("同分保持 x/y 原顺序（不回退旧行为），重叠时仍由先入列者占位") {
        std::vector<rest::TemplatedRest> hits(2);
        hits[0].rest = rest_at(measure::RestKind::kEighth, 220, 38, 12, 20);
        hits[0].rest.confidence = 0.9;
        hits[1].rest = rest_at(measure::RestKind::kQuarter, 222, 24, 13, 36);
        hits[1].rest.confidence = 0.9;
        rest::order_template_candidates(hits);
        CHECK(hits[0].rest.kind == measure::RestKind::kEighth);
        std::vector<measure::StaffRest> rests;
        rest::merge_template_candidates(rests, hits, nullptr);
        REQUIRE(rests.size() == 1);
        CHECK(rests[0].kind == measure::RestKind::kEighth);
    }
    SECTION("无重叠时两者都保留，顺序只影响先入列") {
        std::vector<rest::TemplatedRest> hits(2);
        hits[0].rest = rest_at(measure::RestKind::kEighth, 125, 71, 12, 20);
        hits[0].rest.confidence = 0.9248;
        hits[1].rest = rest_at(measure::RestKind::kQuarter, 160, 60, 13, 36);
        hits[1].rest.confidence = 0.9468;
        rest::order_template_candidates(hits);
        CHECK(hits[0].rest.kind == measure::RestKind::kQuarter);
        std::vector<measure::StaffRest> rests;
        rest::merge_template_candidates(rests, hits, nullptr);
        REQUIRE(rests.size() == 2);
        CHECK(rests[0].kind == measure::RestKind::kQuarter);
        CHECK(rests[1].kind == measure::RestKind::kEighth);
        CHECK(rests[1].box.x == 125);
    }
    SECTION("trace 回填只作用于最终保留候选（原装配行为不变）") {
        std::vector<rest::TemplatedRest> hits(2);
        hits[0].rest = rest_at(measure::RestKind::kQuarter, 222, 24, 13, 36);
        hits[0].rest.confidence = 0.88;
        hits[0].trace_indexes = {0};
        hits[1].rest = rest_at(measure::RestKind::kEighth, 220, 38, 12, 20);
        hits[1].rest.confidence = 0.97;
        hits[1].trace_indexes = {1};
        rest::order_template_candidates(hits);
        std::vector<measure::DecisionTrace> trace(2);
        std::vector<measure::StaffRest> rests;
        rest::merge_template_candidates(rests, hits, &trace);
        REQUIRE(rests.size() == 1);
        CHECK(rests[0].kind == measure::RestKind::kEighth);
        CHECK_FALSE(trace[0].accepted);
        CHECK(trace[1].accepted);
    }
}
