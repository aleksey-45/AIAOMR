// B1：rest 决策表/证据统一入口单测（不改阈值/判定，不写大段快照）：
// - 结构法小矩形 guard 的 evidence/kind 映射与 content_box_missing 诊断；
// - 模板合并 guard（替换/阻断/钩组压制）与整小节回退；
// - 多小节条内容宽 e2e（原 test_multi_row_keep）。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../staff/rest/rest_decision.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace rest = aiaomr::measure::detail::rest;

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

void expect_reject(const rest::RestGlyphDecision& d, const char* kind, const char* label) {
    CHECK_FALSE(d.accepted);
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
        expect_reject(d, "rest_near_note", "rest_near_note");
        CHECK_FALSE(d.content_box_missing);
    }
    SECTION("拍号排除区 → timesig_glyph") {
        rest::RestGlyphContext c = content_context();
        c.timesig_glyph = true;
        expect_reject(rest::evaluate_rest_glyph(rect_features(), c, thresholds),
                      "rest_timesig_glyph", "timesig_glyph");
    }
    SECTION("已接受临时记号框重叠 → accidental_glyph；near_note 仍优先") {
        rest::RestGlyphContext c = content_context();
        c.accidental_glyph = true;
        c.timesig_glyph = true;
        expect_reject(rest::evaluate_rest_glyph(rect_features(), c, thresholds),
                      "rest_accidental_glyph", "accidental_glyph");
        c.near_note = true;
        expect_reject(rest::evaluate_rest_glyph(rect_features(), c, thresholds), "rest_near_note",
                      "rest_near_note");
    }
    SECTION("贴分析带边的局部字形（跨谱表 arpeggio）→ band_clipped") {
        rest::RestGlyphContext c = content_context();
        c.band_clipped = true;
        expect_reject(rest::evaluate_rest_glyph(rect_features(), c, thresholds),
                      "rest_shape_unknown", "band_clipped");
    }
    SECTION("多小节条门按内容宽；缺内容框记 content_box_missing 但不拦常规门") {
        rest::Features f = rect_features();
        f.width_deg = 6.0;
        rest::RestGlyphContext c = content_context();
        rest::RestGlyphDecision d = rest::evaluate_rest_glyph(f, c, thresholds);
        expect_reject(d, "multi_rest_bar", "multi_rest_bar");
        CHECK_FALSE(d.content_box_missing);

        c.has_content_box = false;
        d = rest::evaluate_rest_glyph(f, c, thresholds);
        expect_reject(d, "rest_shape_unknown", "size_gate");
        CHECK(d.content_box_missing);
    }
    SECTION("附点/噪点静默拒绝（不写 evidence）") {
        rest::Features f = rect_features();
        f.width_deg = 0.1;
        f.height_deg = 0.1;
        const rest::RestGlyphDecision d =
            rest::evaluate_rest_glyph(f, content_context(), thresholds);
        expect_reject(d, "", "");
        CHECK_FALSE(d.content_box_missing);
    }
    SECTION("TAB 重叠 → rest_tab_overlap") {
        rest::RestGlyphContext c = content_context();
        c.tab_clear = false;
        expect_reject(rest::evaluate_rest_glyph(rect_features(), c, thresholds), "rest_tab_overlap",
                      "rest_tab_overlap");
    }
    SECTION("全/二形态、形状未知与矩形签名") {
        rest::Features f = rect_features();
        f.anchor = rest::Features::Anchor::kHang;
        rest::RestGlyphDecision d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        CHECK(d.accepted);
        CHECK(d.kind == measure::RestKind::kWhole);
        CHECK(d.anchor_line == 1);

        f.anchor = rest::Features::Anchor::kSit;
        f.bottom_line = 2;
        d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        CHECK(d.accepted);
        CHECK(d.kind == measure::RestKind::kHalf);
        CHECK(d.anchor_line == 2);

        f.anchor = rest::Features::Anchor::kNone;
        d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        expect_reject(d, "rest_shape_unknown", "rest_shape_unknown");

        f.anchor = rest::Features::Anchor::kHang;
        f.area_deg2 = 2.0; // > kRectMaxAreaDeg2 0.95 → 矩形签名失败
        d = rest::evaluate_rest_glyph(f, content_context(), thresholds);
        expect_reject(d, "rest_shape_unknown", "rect_signature");
    }
}

TEST_CASE("B1 rest decision: 已接受临时记号互斥与整字形候选优先",
          "[measure][staff][rest][decision]") {
    SECTION("rest 框落在已接受降号框内 → 重叠；相邻/无记号 → 放行") {
        measure::Accidental accidental;
        accidental.box = common::Rect{49, 90, 24, 76};
        const std::vector<measure::Accidental> accidentals{accidental};
        CHECK(rest::overlaps_accepted_accidental(common::Rect{56, 126, 17, 32}, accidentals));
        CHECK_FALSE(rest::overlaps_accepted_accidental(common::Rect{80, 126, 17, 32}, accidentals));
        CHECK_FALSE(rest::overlaps_accepted_accidental(common::Rect{56, 126, 17, 32}, {}));
    }
    SECTION("锚线局部 8th 命中被 16th 整字形候选覆盖 → 让位；未覆盖锚线候选保留") {
        const std::vector<measure::StaffRest> anchors{
            rest_at(measure::RestKind::kEighth, 2008, 124, 32, 54)};
        const std::vector<measure::StaffRest> full{
            rest_at(measure::RestKind::kSixteenth, 2007, 92, 42, 84)};
        CHECK(rest::drop_anchor_candidates_covered_by_components(anchors, full).empty());
        const std::vector<measure::StaffRest> far_full{
            rest_at(measure::RestKind::kSixteenth, 500, 92, 42, 84)};
        CHECK(rest::drop_anchor_candidates_covered_by_components(anchors, far_full).size() == 1);
        CHECK(rest::drop_anchor_candidates_covered_by_components(anchors, {}).size() == 1);
    }
    SECTION("模板候选落在已接受临时记号框内 → 剔除；远处真 rest 保留") {
        measure::Accidental accidental;
        accidental.box = common::Rect{49, 90, 24, 76};
        std::vector<measure::StaffRest> candidates{
            rest_at(measure::RestKind::kEighth, 56, 126, 17, 32),
            rest_at(measure::RestKind::kEighth, 807, 166, 33, 53)};
        rest::drop_accidental_candidates(candidates, {accidental});
        REQUIRE(candidates.size() == 1);
        CHECK(candidates[0].box.x == 807);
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
    SECTION("长休止压制短候选（16/32 与 32nd→16th 同用）") {
        const std::vector<common::Rect> longer{{10, 10, 20, 40}};
        CHECK(rest::template_suppressed_by_longer_rest(common::Rect{10, 20, 10, 10}, longer));
        CHECK_FALSE(rest::template_suppressed_by_longer_rest(common::Rect{40, 20, 10, 10}, longer));
        CHECK_FALSE(rest::template_suppressed_by_longer_rest(common::Rect{0, 0, 5, 5}, {}));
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
        std::vector<measure::StaffRest> hits(2);
        hits[0] = rest_at(measure::RestKind::kEighth, 220, 38, 12, 20);
        hits[0].confidence = 0.880463;
        hits[1] = rest_at(measure::RestKind::kQuarter, 222, 24, 13, 36);
        hits[1].confidence = 0.970128;
        rest::order_template_candidates(hits);
        REQUIRE(hits.size() == 2);
        CHECK(hits[0].kind == measure::RestKind::kQuarter);
        CHECK(hits[1].kind == measure::RestKind::kEighth);

        std::vector<measure::StaffRest> rests;
        rest::merge_template_candidates(rests, hits);
        REQUIRE(rests.size() == 1);
        CHECK(rests[0].kind == measure::RestKind::kQuarter);
        CHECK(rests[0].box.x == 222);
        CHECK(rests[0].box.y == 24);
    }
    SECTION("同分保持 x/y 原顺序（不回退旧行为），重叠时仍由先入列者占位") {
        std::vector<measure::StaffRest> hits(2);
        hits[0] = rest_at(measure::RestKind::kEighth, 220, 38, 12, 20);
        hits[0].confidence = 0.9;
        hits[1] = rest_at(measure::RestKind::kQuarter, 222, 24, 13, 36);
        hits[1].confidence = 0.9;
        rest::order_template_candidates(hits);
        CHECK(hits[0].kind == measure::RestKind::kEighth);
        std::vector<measure::StaffRest> rests;
        rest::merge_template_candidates(rests, hits);
        REQUIRE(rests.size() == 1);
        CHECK(rests[0].kind == measure::RestKind::kEighth);
    }
    SECTION("无重叠时两者都保留，顺序只影响先入列") {
        std::vector<measure::StaffRest> hits(2);
        hits[0] = rest_at(measure::RestKind::kEighth, 125, 71, 12, 20);
        hits[0].confidence = 0.9248;
        hits[1] = rest_at(measure::RestKind::kQuarter, 160, 60, 13, 36);
        hits[1].confidence = 0.9468;
        rest::order_template_candidates(hits);
        CHECK(hits[0].kind == measure::RestKind::kQuarter);
        std::vector<measure::StaffRest> rests;
        rest::merge_template_candidates(rests, hits);
        REQUIRE(rests.size() == 2);
        CHECK(rests[0].kind == measure::RestKind::kQuarter);
        CHECK(rests[1].kind == measure::RestKind::kEighth);
        CHECK(rests[1].box.x == 125);
    }
}
