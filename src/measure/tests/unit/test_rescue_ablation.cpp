// RESCUE-1：rescue/override 与未 trace guard 的消融开关单测（默认关；仅 env 注入）。
// - 默认 unset：开关不生效，既有 head/rest 判定不变；
// - 逐条关闭 8 条保留规则 / 6 条未 trace guard / "all"：只去掉该条放行效果，trace attempts 仍记；
// - 解析 token/组别名，离开作用域后恢复默认，不泄漏到其它测试。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

#include "../../internal/rescue_ablation.hpp"
#include "../../staff/head/internal.hpp"
#include "../../staff/rest/rest_decision.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace headscan = aiaomr::measure::detail::headscan;
namespace rest = aiaomr::measure::detail::rest;
namespace detail = aiaomr::measure::detail;
namespace ablation = aiaomr::measure::detail::ablation;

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

// 进程内改消融 env 的 RAII（析构恢复 unset，保证默认行为测试不受影响）。
struct AblationEnv {
    explicit AblationEnv(const char* spec) {
        _putenv_s("AIAOMR_RESCUE_ABLATION", spec);
    }
    ~AblationEnv() {
        _putenv_s("AIAOMR_RESCUE_ABLATION", "");
    }
};

} // namespace

TEST_CASE("RESCUE-1 ablation: env 默认关/解析与 head 保留规则、placement override 关闭",
          "[measure][staff][decision][ablation]") {
    using Mask = ablation::Mask;
    CHECK(ablation::parse_mask("") == Mask{0});
    CHECK(ablation::parse_mask("off") == Mask{0});
    CHECK(ablation::parse_mask("all") == ablation::all_mask());
    CHECK(ablation::parse_mask("rescue") == ablation::rule_mask());
    CHECK(ablation::parse_mask("guards") == ablation::guard_mask());
    CHECK(ablation::parse_mask("head.rescue.solid_interior, rest.guard.full_bar") ==
          ((Mask{1} << 0) | (Mask{1} << 6)));
    // 默认（env 未设）：开关全部不生效。
    CHECK_FALSE(ablation::disabled_by_token("head.rescue.solid_interior"));
    CHECK_FALSE(ablation::disabled_by_token("rest.guard.full_bar"));

    {
        const AblationEnv env("head.rescue.solid_interior");
        const headscan::HeadDecision d = headscan::evaluate_head(solid(0.60, 0.90), kOptions);
        CHECK_FALSE(d.accepted);
        CHECK_FALSE(row(d, Rule::kSolidInterior).passed);
        CHECK(row(d, Rule::kSolidInterior).trace);
        CHECK(has_reason(d, Rule::kSolidInterior, "ablation_disabled"));
    }
    {
        const AblationEnv env("head.rescue.hollow_coverage_narrow");
        headscan::HeadObservation narrow = hollow(Group::kHollowSmall, 0.60);
        narrow.coverage = 0.79;
        const headscan::HeadDecision d = headscan::evaluate_head(narrow, kOptions);
        CHECK_FALSE(d.accepted);
        CHECK_FALSE(row(d, Rule::kHollowCoverageNarrow).passed);
        CHECK(has_reason(d, Rule::kHollowCoverageNarrow, "ablation_disabled"));
    }
    {
        const AblationEnv env("head.rescue.whole_note_geometry");
        const headscan::HeadDecision d =
            headscan::evaluate_head(hollow(Group::kHollowLarge, 0.45), kOptions);
        CHECK_FALSE(d.accepted);
        CHECK_FALSE(row(d, Rule::kWholeNoteGeometry).passed);
        CHECK(has_reason(d, Rule::kWholeNoteGeometry, "ablation_disabled"));
    }
    {
        const AblationEnv env("head.override.offstaff_tolerance");
        const headscan::PlacementDecision p =
            headscan::evaluate_head_placement(0.35, 12, 2.0, 0.90, kOptions);
        CHECK_FALSE(p.override_passed);
        CHECK_FALSE(p.accepted);
        CHECK(p.override_check.trace);
        CHECK_FALSE(p.override_check.passed);
        CHECK(std::string(p.override_check.reason) == "ablation_disabled");
        CHECK(std::string(p.reason) == "ablation_override_disabled");
    }
    {
        const AblationEnv env("all");
        CHECK(ablation::disabled_by_token("head.rescue.solid_interior"));
        CHECK(ablation::disabled_by_token("rest.guard.full_bar"));
        CHECK_FALSE(headscan::evaluate_head(solid(0.60, 0.90), kOptions).accepted);
    }
    // RAII 恢复后回到默认：规则重新放行（不把消融状态泄漏到其它测试）。
    CHECK(headscan::evaluate_head(solid(0.60, 0.90), kOptions).accepted);
    CHECK_FALSE(ablation::disabled_by_token("head.rescue.solid_interior"));
}

TEST_CASE("RESCUE-1 ablation: rest 保留规则/未 trace guard 逐条关闭语义",
          "[measure][staff][rest][decision][ablation]") {
    const measure::RestThresholds thresholds;
    // rest.guard.template_replace：关闭后模板命中不再替换已有同类型结构休止（保留原结果）。
    {
        const std::vector<measure::StaffRest> existing{
            rest_at(measure::RestKind::kQuarter, 10, 10, 20, 40)};
        const measure::StaffRest hit = rest_at(measure::RestKind::kQuarter, 12, 11, 20, 40);
        const rest::TemplateMergeDecision normal = rest::evaluate_template_merge(hit, existing);
        CHECK(normal.keep);
        CHECK(normal.replace.size() == 1);
        const AblationEnv env("rest.guard.template_replace");
        const rest::TemplateMergeDecision off = rest::evaluate_template_merge(hit, existing);
        CHECK_FALSE(off.keep);
        CHECK(off.replace.empty());
    }
    // rest.guard.template_blocked：关闭后异类型重叠不再阻断（模板命中会追加）。
    {
        const std::vector<measure::StaffRest> existing{
            rest_at(measure::RestKind::kWhole, 10, 10, 30, 12)};
        const measure::StaffRest hit = rest_at(measure::RestKind::kQuarter, 12, 11, 20, 40);
        CHECK_FALSE(rest::evaluate_template_merge(hit, existing).keep);
        const AblationEnv env("rest.guard.template_blocked");
        CHECK(rest::evaluate_template_merge(hit, existing).keep);
    }
    // rest.guard.multi_suppressed：关闭后不再压制与 16/32 钩组重叠的 quarter/eighth 命中。
    {
        const std::vector<common::Rect> multi{{10, 10, 20, 40}};
        CHECK(rest::template_suppressed_by_multi_group(common::Rect{10, 20, 10, 10}, multi));
        const AblationEnv env("rest.guard.multi_suppressed");
        CHECK_FALSE(rest::template_suppressed_by_multi_group(common::Rect{10, 20, 10, 10}, multi));
    }
    // rest.guard.full_bar / full_bar_fallback：关闭整小节判定或缺内容框回退。
    {
        CHECK(rest::evaluate_full_bar(measure::RestKind::kWhole, common::Rect{90, 80, 20, 8}, true,
                                      false, 200, 1, common::Rect{50, 0, 100, 150})
                  .full_bar);
        const AblationEnv env("rest.guard.full_bar");
        const rest::FullBarDecision off =
            rest::evaluate_full_bar(measure::RestKind::kWhole, common::Rect{90, 80, 20, 8}, true,
                                    false, 200, 1, common::Rect{50, 0, 100, 150});
        CHECK_FALSE(off.full_bar);
        CHECK_FALSE(off.fallback_evidence);
    }
    {
        const rest::FullBarDecision fallback = rest::evaluate_full_bar(
            measure::RestKind::kWhole, common::Rect{90, 80, 20, 8}, true, false, 200, 1, {});
        CHECK(fallback.full_bar);
        CHECK(fallback.fallback_evidence);
        const AblationEnv env("rest.guard.full_bar_fallback");
        const rest::FullBarDecision off = rest::evaluate_full_bar(
            measure::RestKind::kWhole, common::Rect{90, 80, 20, 8}, true, false, 200, 1, {});
        CHECK_FALSE(off.full_bar);
        CHECK_FALSE(off.fallback_evidence);
    }
    // rest.guard.multi_rest_gate_skipped：缺内容框时不再跳过多小节条门，按多小节条 fail-closed。
    {
        rest::Features f = rect_features();
        f.width_deg = 6.0;
        rest::RestGlyphContext c = content_context();
        c.has_content_box = false;
        const rest::RestGlyphDecision normal = rest::evaluate_rest_glyph(f, c, thresholds);
        CHECK(normal.content_box_missing);
        CHECK(std::string(normal.rule_id) == "rest.gate.size");
        const AblationEnv env("rest.guard.multi_rest_gate_skipped");
        const rest::RestGlyphDecision off = rest::evaluate_rest_glyph(f, c, thresholds);
        CHECK_FALSE(off.accepted);
        CHECK(std::string(off.rule_id) == "rest.gate.multi_rest_bar");
        CHECK(std::string(off.evidence_kind) == "multi_rest_bar");
        CHECK_FALSE(off.content_box_missing);
    }
    // rest.override.tab_unavailable：关闭后 trace 记 passed=false/accepted=false 且 reason
    // 标明消融。
    {
        const auto normal = rest::evaluate_tab_unavailable(false, 2, 3);
        REQUIRE(normal.has_value());
        CHECK(normal->passed);
        CHECK(normal->accepted);
        const AblationEnv env("rest.override.tab_unavailable");
        const auto off = rest::evaluate_tab_unavailable(false, 2, 3);
        REQUIRE(off.has_value());
        CHECK_FALSE(off->passed);
        CHECK_FALSE(off->accepted);
        CHECK(off->reason == "ablation_disabled");
    }
    // 折叠后行为进入 rest decision：tab_abstain 默认放弃 TAB-clear；关闭 override 时按门拒绝。
    {
        rest::Features f = rect_features();
        f.anchor = rest::Features::Anchor::kHang;
        rest::RestGlyphContext c = content_context();
        c.tab_clear = false;
        c.tab_abstain = true;
        CHECK(rest::evaluate_rest_glyph(f, c, thresholds).accepted);
        const AblationEnv env("rest.override.tab_unavailable");
        const rest::RestGlyphDecision off = rest::evaluate_rest_glyph(f, c, thresholds);
        CHECK_FALSE(off.accepted);
        CHECK(std::string(off.rule_id) == "rest.gate.tab_clear");
        CHECK(std::string(off.evidence_kind) == "rest_tab_overlap");
    }
    // "all" 同时覆盖 rest 规则与 guard；离开作用域后恢复默认。
    {
        const AblationEnv env("all");
        CHECK(ablation::disabled_by_token("rest.template.extra_hook_gate"));
        CHECK(ablation::disabled_by_token("rest.guard.full_bar"));
        const auto off = rest::evaluate_tab_unavailable(false, 2, 3);
        REQUIRE(off.has_value());
        CHECK_FALSE(off->accepted);
    }
    CHECK_FALSE(ablation::disabled_by_token("rest.override.tab_unavailable"));
    const auto restored = rest::evaluate_tab_unavailable(false, 2, 3);
    REQUIRE(restored.has_value());
    CHECK(restored->accepted);
}
