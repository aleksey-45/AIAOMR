#include "catch_amalgamated.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "assertions.hpp"

#include "aiaomr/common/row_spec.hpp"
#include "../../internal/image_ops.hpp"
#include "../../system/layout.hpp"

namespace {

using aiaomr::common::Instrument;
using aiaomr::common::RowDisposition;
using aiaomr::common::RowKind;
using aiaomr::common::RowPlan;
using aiaomr::common::RowSpec;
using aiaomr::common::SystemBinding;
using aiaomr::common::SystemRowPattern;
using aiaomr::purify::PurifyWarning;
using aiaomr::purify::ScoreSystem;
using aiaomr::purify::detail::build_systems;
using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::SystemLayoutParams;

GrayImage blank(int width, int height) {
    GrayImage gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return gray;
}

void paint_line(GrayImage& gray, int y) {
    for (int x = 0; x < gray.width; ++x) {
        gray.pixels[gray.index(x, y)] = 0;
    }
}

void paint_staff(GrayImage& gray, int top, int spacing) {
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, top + line * spacing);
    }
}

void paint_tab(GrayImage& gray, int top, int spacing) {
    for (int line = 0; line < 4; ++line) {
        paint_line(gray, top + line * spacing);
    }
}

// 200x190：1 条系统，2 个 staff（线距 8、块间距 32）+ TAB（弦距 12）→ [staff, staff, tab]。
GrayImage two_staff_tab_page() {
    GrayImage gray = blank(200, 190);
    paint_staff(gray, 10, 8);
    paint_staff(gray, 74, 8);
    paint_tab(gray, 138, 12);
    return gray;
}

// 200x300：2 条系统，各 [staff, tab]（staff 线距 8；system 间距 60=7.5s）。
GrayImage two_system_page() {
    GrayImage gray = blank(200, 300);
    paint_staff(gray, 10, 8);
    paint_tab(gray, 74, 12);
    paint_staff(gray, 170, 8);
    paint_tab(gray, 234, 12);
    return gray;
}

RowSpec row(RowKind kind, Instrument instrument = Instrument::kUnknown,
            RowDisposition disposition = RowDisposition::kKeep) {
    RowSpec spec;
    spec.kind = kind;
    spec.instrument = instrument;
    spec.disposition = disposition;
    return spec;
}

RowPlan plan_of(std::vector<SystemRowPattern> patterns) {
    RowPlan plan;
    plan.patterns = std::move(patterns);
    return plan;
}

SystemRowPattern pattern_of(std::vector<RowSpec> rows,
                            std::optional<SystemBinding> binding = std::nullopt) {
    SystemRowPattern pattern;
    pattern.rows = std::move(rows);
    pattern.binding = binding;
    return pattern;
}

bool has_warning(const std::vector<PurifyWarning>& warnings, const char* code) {
    return aiaomr::test_support::has_warning_code(warnings, code);
}

} // namespace

TEST_CASE("row plan: 2 staff + TAB 单 pattern 匹配、~ 保留与元数据透传",
          "[purify][system][row_plan]") {
    RowSpec bass = row(RowKind::kStaff, Instrument::kBass);
    bass.track = std::string("bass_1");
    bass.target = true;
    bass.transpose_semitones = -12;
    const RowPlan plan = plan_of({pattern_of(
        {row(RowKind::kNumber), row(RowKind::kStaff, Instrument::kVocal, RowDisposition::kDrop),
         bass, row(RowKind::kTab)})});
    std::vector<PurifyWarning> warnings;
    auto built = build_systems(two_staff_tab_page(), plan, SystemLayoutParams{}, warnings);
    REQUIRE(built.ok());
    const auto systems = built.take();
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    CHECK_FALSE(system.layout_inferred);
    CHECK(system.missing_rows.empty());
    REQUIRE(system.mark_rows == std::vector<int>{0});
    REQUIRE(system.rows.size() == 4);
    CHECK(system.rows[0].kind == RowKind::kNumber);
    CHECK(system.rows[0].lines.empty());
    CHECK(system.rows[1].kind == RowKind::kStaff);
    CHECK(system.rows[1].instrument == Instrument::kVocal);
    CHECK(system.rows[1].disposition == RowDisposition::kDrop);
    CHECK_FALSE(system.rows[1].track.has_value());
    CHECK(system.rows[2].kind == RowKind::kStaff);
    CHECK(system.rows[2].instrument == Instrument::kBass);
    CHECK(system.rows[2].track == std::optional<std::string>{"bass_1"});
    CHECK(system.rows[2].target);
    CHECK(system.rows[2].transpose_semitones == std::optional<int>{-12});
    CHECK(system.rows[2].disposition == RowDisposition::kKeep);
    CHECK(system.rows[3].kind == RowKind::kTab);
    CHECK(system.rows[3].lines.size() == 4);
    CHECK_FALSE(has_warning(warnings, "declared_row_mismatch"));
    CHECK_FALSE(has_warning(warnings, "dropped_row_missing"));
    CHECK_FALSE(has_warning(warnings, "undeclared_row_dropped"));
}

TEST_CASE("row plan: 未绑定按块类型匹配，绑定按页/页内 system 序生效",
          "[purify][system][row_plan]") {
    const RowSpec piano = row(RowKind::kStaff, Instrument::kPiano);
    const RowSpec bass = row(RowKind::kStaff, Instrument::kBass);
    const RowSpec tab = row(RowKind::kTab);
    // pattern0 绑定 @1.2（bass）；pattern1 未绑定（piano）→ system1 用未绑定，system2 用绑定。
    const RowPlan plan =
        plan_of({pattern_of({bass, tab}, SystemBinding{1, 2}), pattern_of({piano, tab})});
    std::vector<PurifyWarning> warnings;
    auto built = build_systems(two_system_page(), plan, SystemLayoutParams{}, warnings);
    REQUIRE(built.ok());
    const auto systems = built.take();
    REQUIRE(systems.size() == 2);
    REQUIRE(systems[0].rows.size() == 2);
    REQUIRE(systems[1].rows.size() == 2);
    CHECK(systems[0].rows[0].instrument == Instrument::kPiano);
    CHECK(systems[1].rows[0].instrument == Instrument::kBass);
    CHECK(systems[0].rows[1].kind == RowKind::kTab);
    // 绑定页号 2（page_index=1）只在该页生效：system1 命中绑定的 guitar，system2 用未绑定 piano。
    const RowPlan page2 =
        plan_of({pattern_of({row(RowKind::kStaff, Instrument::kGuitar), tab}, SystemBinding{2, 1}),
                 pattern_of({piano, tab})});
    std::vector<PurifyWarning> page2_warnings;
    auto page2_built =
        build_systems(two_system_page(), page2, SystemLayoutParams{}, page2_warnings, 1);
    REQUIRE(page2_built.ok());
    const auto page2_systems = page2_built.take();
    REQUIRE(page2_systems.size() == 2);
    CHECK(page2_systems[0].rows[0].instrument == Instrument::kGuitar);
    CHECK(page2_systems[1].rows[0].instrument == Instrument::kPiano);
}

TEST_CASE("row plan: 未绑定不同规格同时命中报歧义，绑定可消歧", "[purify][system][row_plan]") {
    const RowSpec piano = row(RowKind::kStaff, Instrument::kPiano);
    const RowSpec bass = row(RowKind::kStaff, Instrument::kBass);
    const RowSpec tab = row(RowKind::kTab);
    const RowPlan ambiguous = plan_of({pattern_of({piano, tab}), pattern_of({bass, tab})});
    std::vector<PurifyWarning> warnings;
    auto built = build_systems(two_system_page(), ambiguous, SystemLayoutParams{}, warnings);
    REQUIRE_FALSE(built.ok());
    CHECK(built.error().code == aiaomr::common::ErrorCode::kPurifyFailed);
    CHECK(built.error().message.find("row plan ambiguous at page 1 system 1") != std::string::npos);
    const RowPlan bound = plan_of({pattern_of({piano, tab}, SystemBinding{1, 1}),
                                   pattern_of({bass, tab}, SystemBinding{1, 2})});
    std::vector<PurifyWarning> bound_warnings;
    auto resolved = build_systems(two_system_page(), bound, SystemLayoutParams{}, bound_warnings);
    REQUIRE(resolved.ok());
    const auto systems = resolved.take();
    REQUIRE(systems.size() == 2);
    CHECK(systems[0].rows[0].instrument == Instrument::kPiano);
    CHECK(systems[1].rows[0].instrument == Instrument::kBass);
}

TEST_CASE("row plan: ~ 缺失只 warning，kept 缺失仍 declared_row_mismatch",
          "[purify][system][row_plan]") {
    const RowSpec piano = row(RowKind::kStaff, Instrument::kPiano);
    const RowSpec bass = row(RowKind::kStaff, Instrument::kBass);
    const RowSpec vocal = row(RowKind::kStaff, Instrument::kVocal, RowDisposition::kDrop);
    const RowSpec guitar = row(RowKind::kStaff, Instrument::kGuitar, RowDisposition::kDrop);
    const RowSpec tab = row(RowKind::kTab);
    // 全中：~ 行保留在 rows（disposition=kDrop），无缺行 warning。
    {
        std::vector<PurifyWarning> warnings;
        auto built = build_systems(two_staff_tab_page(), plan_of({pattern_of({vocal, bass, tab})}),
                                   SystemLayoutParams{}, warnings);
        REQUIRE(built.ok());
        const auto systems = built.take();
        REQUIRE(systems.size() == 1);
        REQUIRE(systems[0].rows.size() == 3);
        CHECK(systems[0].rows[0].disposition == RowDisposition::kDrop);
        CHECK(systems[0].rows[1].instrument == Instrument::kBass);
        CHECK_FALSE(has_warning(warnings, "declared_row_mismatch"));
        CHECK_FALSE(has_warning(warnings, "dropped_row_missing"));
    }
    // ~ 行缺一个（页只有 2 staff）：只 dropped_row_missing，missing_rows 仍列出缺失行。
    {
        std::vector<PurifyWarning> warnings;
        auto built =
            build_systems(two_staff_tab_page(), plan_of({pattern_of({piano, vocal, guitar, tab})}),
                          SystemLayoutParams{}, warnings);
        REQUIRE(built.ok());
        const auto systems = built.take();
        REQUIRE(systems.size() == 1);
        CHECK(systems[0].missing_rows == std::vector<RowKind>{RowKind::kStaff});
        CHECK(has_warning(warnings, "dropped_row_missing"));
        CHECK_FALSE(has_warning(warnings, "declared_row_mismatch"));
    }
    // kept 行缺一个：declared_row_mismatch，无 dropped_row_missing。
    {
        std::vector<PurifyWarning> warnings;
        auto built =
            build_systems(two_staff_tab_page(), plan_of({pattern_of({piano, vocal, bass, tab})}),
                          SystemLayoutParams{}, warnings);
        REQUIRE(built.ok());
        const auto systems = built.take();
        REQUIRE(systems.size() == 1);
        CHECK(systems[0].missing_rows == std::vector<RowKind>{RowKind::kStaff});
        CHECK(has_warning(warnings, "declared_row_mismatch"));
        CHECK_FALSE(has_warning(warnings, "dropped_row_missing"));
    }
}

TEST_CASE("row plan: 绑定到不存在的 system 显式报缺失", "[purify][system][row_plan]") {
    const RowSpec piano = row(RowKind::kStaff, Instrument::kPiano);
    const RowSpec tab = row(RowKind::kTab);
    const RowPlan plan =
        plan_of({pattern_of({row(RowKind::kStaff, Instrument::kBass), tab}, SystemBinding{1, 3}),
                 pattern_of({piano, tab})});
    std::vector<PurifyWarning> warnings;
    auto built = build_systems(two_system_page(), plan, SystemLayoutParams{}, warnings);
    REQUIRE(built.ok());
    const auto systems = built.take();
    REQUIRE(systems.size() == 2);
    CHECK(systems[0].rows[0].instrument == Instrument::kPiano);
    CHECK(systems[1].rows[0].instrument == Instrument::kPiano);
    CHECK(has_warning(warnings, "row_plan_binding_missing"));
}
