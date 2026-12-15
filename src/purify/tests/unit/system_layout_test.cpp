#include "catch_amalgamated.hpp"

#include <algorithm>
#include <span>
#include <string_view>
#include <vector>

#include "assertions.hpp"

#include "../../internal/image_ops.hpp"
#include "../../system/layout.hpp"

namespace {

using aiaomr::common::RowKind;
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
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = 0; x < gray.width; ++x) {
        gray.pixels[gray.index(x, y)] = 0;
    }
}

void paint_line_span(GrayImage& gray, int y, int x0, int x1) {
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = std::max(0, x0); x < std::min(gray.width, x1); ++x) {
        gray.pixels[gray.index(x, y)] = 0;
    }
}

// 400x400：五线在 60..140（线距 20），TAB 在 230..320（弦距 30）。
// staff→TAB 间隔 90 = 4.5×线距，TAB 弦距 1.5×线距，与实测拼接页的 4.3–4.6×、1.5× 一致。
GrayImage staff_tab_page() {
    GrayImage gray = blank(400, 400);
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, 60 + line * 20);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(gray, 230 + line * 30);
    }
    return gray;
}

// 400x3100 的净化拼接页：4 组 staff(5 线,13 px) + TAB(4 线,20 px)。
// staff→TAB 60 px（4.6s）、相邻系统之间 190 px（14.6s）——页高比例阈值
// （4%H=124、12%H=372）在这种几何上会把 staff/TAB 和相邻系统并块。
GrayImage stitched_page() {
    GrayImage gray = blank(400, 3100);
    for (int system = 0; system < 4; ++system) {
        const int base = 60 + system * 362;
        for (int line = 0; line < 5; ++line) {
            paint_line(gray, base + line * 13);
        }
        for (int line = 0; line < 4; ++line) {
            paint_line(gray, base + 112 + line * 20);
        }
    }
    return gray;
}

// 400x760：3 条系统，staff 线距 15、TAB 弦距 22、staff→TAB 67，系统间隔只有 45 px。
// 旧 3.2s=48 的分块阈值会把 TAB 与下一系统的 staff 并成 9 行块（M2）。
GrayImage tight_systems_page() {
    GrayImage gray = blank(400, 760);
    for (int system = 0; system < 3; ++system) {
        const int base = 60 + system * 238;
        for (int line = 0; line < 5; ++line) {
            paint_line(gray, base + line * 15);
        }
        for (int line = 0; line < 4; ++line) {
            paint_line(gray, base + 127 + line * 22);
        }
    }
    return gray;
}

// 400x400：staff 线距 13；TAB 缺一根弦（172、192、232，缺 212），
// 2.2s=29 的块 gap 会把它切成 2 行 + 1 行，结构判定要拼回同一块 TAB。
GrayImage missing_tab_string_page() {
    GrayImage gray = blank(400, 400);
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, 60 + line * 13);
    }
    paint_line(gray, 172);
    paint_line(gray, 192);
    paint_line(gray, 232);
    return gray;
}

// 400x300：只有 4 根线（60..135，间距 25），检测器会把它们当成唯一一个线块。
GrayImage tab_only_page() {
    GrayImage gray = blank(400, 300);
    for (int line = 0; line < 4; ++line) {
        paint_line(gray, 60 + line * 25);
    }
    return gray;
}

// 1000×2350：4 条全宽系统（staff 线距 29/30 交替、TAB 弦距 44/45、staff→TAB 102 px），
// 页底第 5 条系统只占 58% 页宽（< 60% 固定线行比例）。与 staff_gallery page3 末行同构：
// 全页检测会整行漏掉它，只能靠残区相对阈值找线；残区只有一条系统时局部 gap 直方图每个
// 值只出现 1–2 次，间距会退化成 37，TAB 块被误判成 staff、整条带因缺 TAB 被丢。
GrayImage short_bottom_band_page() {
    GrayImage gray = blank(1000, 2350);
    for (int system = 0; system < 4; ++system) {
        const int base = 60 + system * 450;
        for (const int offset : {0, 29, 59, 88, 118}) {
            paint_line(gray, base + offset);
        }
        for (const int offset : {220, 264, 309, 353}) {
            paint_line(gray, base + offset);
        }
    }
    const int base = 1860;
    for (const int offset : {0, 29, 59, 88, 118}) {
        paint_line_span(gray, base + offset, 0, 580);
    }
    for (const int offset : {240, 284, 329, 373}) {
        paint_line_span(gray, base + offset, 0, 580);
    }
    return gray;
}

std::vector<ScoreSystem> layout(const GrayImage& gray, std::vector<RowKind> declared,
                                std::vector<PurifyWarning>& warnings) {
    return build_systems(gray, declared, SystemLayoutParams{}, warnings);
}

}  // namespace

TEST_CASE("system layout: 空声明按 staff+tab 推断", "[purify][system][layout]") {
    const GrayImage gray = staff_tab_page();
    std::vector<PurifyWarning> warnings;
    const auto systems =
        build_systems(gray, std::span<const RowKind>{}, SystemLayoutParams{}, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    CHECK(system.layout_inferred);
    REQUIRE(system.rows.size() == 2);
    CHECK(system.rows[0].kind == RowKind::kStaff);
    CHECK(system.rows[0].lines.size() == 5);
    CHECK(system.rows[1].kind == RowKind::kTab);
    CHECK(system.rows[1].lines.size() == 4);
    CHECK(system.deg == Catch::Approx(20.0f));
    CHECK_FALSE(system.deg_estimated);
    CHECK(aiaomr::test_support::has_warning_code(warnings, "rows_inferred"));
    // core.y0 = 60-2, core.y1 = 320+2；上白边 round((2.5+1.2)×20)=74 把带顶压到 0。
    CHECK(system.core.y == 58);
    CHECK(system.core.y1() == 322);
    CHECK(system.band.y == 0);
    CHECK(system.band.y1() == 346);
    CHECK(system.clipped_top);
    CHECK_FALSE(system.clipped_bottom);
    CHECK(aiaomr::test_support::has_warning_code(warnings, "system_band_clipped"));
}

TEST_CASE("system layout: 声明 staff,tab 严格配对", "[purify][system][layout]") {
    const GrayImage gray = staff_tab_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, {RowKind::kStaff, RowKind::kTab}, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    CHECK_FALSE(system.layout_inferred);
    REQUIRE(system.rows.size() == 2);
    CHECK(system.rows[0].kind == RowKind::kStaff);
    REQUIRE(system.rows[0].lines.size() == 5);
    CHECK(system.rows[0].lines.front() == Catch::Approx(60.0f));
    CHECK(system.rows[0].lines.back() == Catch::Approx(140.0f));
    CHECK(system.rows[1].kind == RowKind::kTab);
    REQUIRE(system.rows[1].lines.size() == 4);
    CHECK(system.rows[1].lines.front() == Catch::Approx(230.0f));
    CHECK(system.rows[1].lines.back() == Catch::Approx(320.0f));
    CHECK(system.missing_rows.empty());
    CHECK(system.mark_rows.empty());
    CHECK(system.deg == Catch::Approx(20.0f));
    CHECK_FALSE(aiaomr::test_support::has_warning_code(warnings, "declared_row_mismatch"));
    CHECK_FALSE(aiaomr::test_support::has_warning_code(warnings, "undeclared_row_dropped"));
}

TEST_CASE("system layout: 只声明 staff 时 TAB 块被丢弃", "[purify][system][layout]") {
    const GrayImage gray = staff_tab_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, {RowKind::kStaff}, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    REQUIRE(system.rows.size() == 1);
    CHECK(system.rows[0].kind == RowKind::kStaff);
    CHECK(system.rows[0].lines.size() == 5);
    // 未声明的 TAB 块不进入 band：core 只到 staff 末线 + 2，band 下边只加 1.2×20。
    CHECK(system.core.y1() == 142);
    CHECK(system.band.y1() == 166);
    CHECK(aiaomr::test_support::has_warning_code(warnings, "undeclared_row_dropped"));
}

TEST_CASE("system layout: 纯空白页为空并报 systems_not_found", "[purify][system][layout]") {
    const GrayImage gray = blank(200, 120);
    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, {}, warnings);
    CHECK(systems.empty());
    CHECK(aiaomr::test_support::has_warning_code(warnings, "systems_not_found"));
}

TEST_CASE("system layout: 只有 TAB 行时 deg 按弦距换算", "[purify][system][layout]") {
    const GrayImage gray = tab_only_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, {RowKind::kTab}, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    REQUIRE(system.rows.size() == 1);
    CHECK(system.rows[0].kind == RowKind::kTab);
    REQUIRE(system.rows[0].lines.size() == 4);
    CHECK(system.deg_estimated);
    // 弦距 25 / 1.5 = 16.666…，四舍五入到 0.1 → 16.7。
    CHECK(system.deg == Catch::Approx(16.7f));
}

TEST_CASE("system layout: 缺行保留 band 并报 declared_row_mismatch", "[purify][system][layout]") {
    const GrayImage gray = tab_only_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, {RowKind::kStaff, RowKind::kTab}, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    REQUIRE(system.rows.size() == 1);
    CHECK(system.rows[0].kind == RowKind::kStaff);
    CHECK(system.rows[0].lines.size() == 4);
    REQUIRE(system.missing_rows.size() == 1);
    CHECK(system.missing_rows[0] == RowKind::kTab);
    CHECK(aiaomr::test_support::has_warning_code(warnings, "declared_row_mismatch"));
    CHECK_FALSE(aiaomr::test_support::has_warning_code(warnings, "declared_rows_not_found"));
}

TEST_CASE("system layout: 声明行全都不匹配时整条 band 丢弃", "[purify][system][layout]") {
    // 3 线块 + 2 线块：3 线块能成带但低于 kStaff 的 4 线下限，声明 staff 时匹配不上；
    // 2 线块（页边残线）在检测阶段就被丢弃，不单独成系统。
    GrayImage gray = blank(400, 300);
    paint_line(gray, 60);
    paint_line(gray, 85);
    paint_line(gray, 110);
    paint_line(gray, 260);
    paint_line(gray, 280);
    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, {RowKind::kStaff}, warnings);
    CHECK(systems.empty());
    CHECK(aiaomr::test_support::has_warning_code(warnings, "declared_rows_not_found"));
}

TEST_CASE("system layout: kNumber 行占 rows 下标但不消耗线块", "[purify][system][layout]") {
    const GrayImage gray = staff_tab_page();
    std::vector<PurifyWarning> warnings;
    const auto systems =
        layout(gray, {RowKind::kNumber, RowKind::kStaff, RowKind::kTab}, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    REQUIRE(system.rows.size() == 3);
    CHECK(system.rows[0].kind == RowKind::kNumber);
    CHECK(system.rows[0].lines.empty());
    CHECK(system.rows[1].kind == RowKind::kStaff);
    CHECK(system.rows[2].kind == RowKind::kTab);
    REQUIRE(system.mark_rows.size() == 1);
    CHECK(system.mark_rows[0] == 0);
    CHECK(system.missing_rows.empty());
    CHECK(system.deg == Catch::Approx(20.0f));
}

TEST_CASE("system layout: 拼接页按线距自适应得到 4 条系统", "[purify][system][layout]") {
    const GrayImage gray = stitched_page();
    std::vector<PurifyWarning> warnings;
    // 推断路径：旧的比例阈值会把这 4 条系统并成 2 条（staff/TAB 并块）。
    const auto inferred = build_systems(gray, std::span<const RowKind>{},
                                        SystemLayoutParams{}, warnings);
    REQUIRE(inferred.size() == 4);
    for (const ScoreSystem& system : inferred) {
        CHECK(system.layout_inferred);
        REQUIRE(system.rows.size() == 2);
        CHECK(system.rows[0].kind == RowKind::kStaff);
        CHECK(system.rows[0].lines.size() == 5);
        CHECK(system.rows[1].kind == RowKind::kTab);
        CHECK(system.rows[1].lines.size() == 4);
        CHECK(system.deg == Catch::Approx(13.0f));
    }
    // 严格路径：声明 staff,tab 时每个系统都要能按声明配对，不能全落进 missing_rows。
    std::vector<PurifyWarning> declared_warnings;
    const auto declared = layout(gray, {RowKind::kStaff, RowKind::kTab}, declared_warnings);
    REQUIRE(declared.size() == 4);
    for (const ScoreSystem& system : declared) {
        CHECK(system.missing_rows.empty());
        REQUIRE(system.rows.size() == 2);
        CHECK(system.rows[0].kind == RowKind::kStaff);
        CHECK(system.rows[0].lines.size() == 5);
        CHECK(system.rows[1].kind == RowKind::kTab);
        CHECK(system.rows[1].lines.size() == 4);
    }
    CHECK_FALSE(aiaomr::test_support::has_warning_code(declared_warnings, "declared_rows_not_found"));
}

TEST_CASE("system layout: 页底短系统在线距交替时仍成带", "[purify][system][layout]") {
    // 修复前残区局部间距被估成 37：TAB 44/37≈1.20 落进 staff 容差（|ratio-1|≤0.25），
    // 整条末行因缺 TAB 被丢，只剩 4 条全宽系统。
    const GrayImage gray = short_bottom_band_page();
    std::vector<PurifyWarning> warnings;
    const auto systems =
        build_systems(gray, std::span<const RowKind>{}, SystemLayoutParams{}, warnings);
    REQUIRE(systems.size() == 5);
    for (const ScoreSystem& system : systems) {
        CHECK(system.layout_inferred);
        REQUIRE(system.rows.size() == 2);
        CHECK(system.rows[0].kind == RowKind::kStaff);
        CHECK(system.rows[0].lines.size() == 5);
        CHECK(system.rows[1].kind == RowKind::kTab);
        CHECK(system.rows[1].lines.size() == 4);
    }
    const ScoreSystem& last = systems.back();
    CHECK(last.rows[0].lines == std::vector<float>{1860.0f, 1889.0f, 1919.0f, 1948.0f, 1978.0f});
    CHECK(last.rows[1].lines == std::vector<float>{2100.0f, 2144.0f, 2189.0f, 2233.0f});
    CHECK(last.deg == Catch::Approx(29.5f));
    CHECK_FALSE(last.clipped_bottom);
}

TEST_CASE("system layout: 紧邻系统（间隔 45 px）不被误并", "[purify][system][layout]") {
    const GrayImage gray = tight_systems_page();
    std::vector<PurifyWarning> warnings;
    const auto inferred =
        build_systems(gray, std::span<const RowKind>{}, SystemLayoutParams{}, warnings);
    REQUIRE(inferred.size() == 3);
    for (const ScoreSystem& system : inferred) {
        REQUIRE(system.rows.size() == 2);
        CHECK(system.rows[0].kind == RowKind::kStaff);
        CHECK(system.rows[0].lines.size() == 5);
        CHECK(system.rows[1].kind == RowKind::kTab);
        CHECK(system.rows[1].lines.size() == 4);
        CHECK(system.deg == Catch::Approx(15.0f));
    }
    std::vector<PurifyWarning> declared_warnings;
    const auto declared = layout(gray, {RowKind::kStaff, RowKind::kTab}, declared_warnings);
    REQUIRE(declared.size() == 3);
    for (const ScoreSystem& system : declared) {
        CHECK(system.missing_rows.empty());
        REQUIRE(system.rows.size() == 2);
        CHECK(system.rows[0].lines.size() == 5);
        CHECK(system.rows[1].lines.size() == 4);
    }
}

TEST_CASE("system layout: 缺一根 TAB 弦仍拼成一块 TAB", "[purify][system][layout]") {
    const GrayImage gray = missing_tab_string_page();
    std::vector<PurifyWarning> warnings;
    const auto inferred =
        build_systems(gray, std::span<const RowKind>{}, SystemLayoutParams{}, warnings);
    REQUIRE(inferred.size() == 1);
    const ScoreSystem& system = inferred[0];
    REQUIRE(system.rows.size() == 2);
    CHECK(system.rows[0].kind == RowKind::kStaff);
    CHECK(system.rows[0].lines.size() == 5);
    CHECK(system.rows[1].kind == RowKind::kTab);
    CHECK(system.rows[1].lines.size() == 3);
    CHECK(system.deg == Catch::Approx(13.0f));
    std::vector<PurifyWarning> declared_warnings;
    const auto declared = layout(gray, {RowKind::kStaff, RowKind::kTab}, declared_warnings);
    REQUIRE(declared.size() == 1);
    CHECK(declared[0].missing_rows.empty());
    REQUIRE(declared[0].rows.size() == 2);
    CHECK(declared[0].rows[1].lines.size() == 3);
}

TEST_CASE("system layout: TAB-only 页推断为 tab 行", "[purify][system][layout]") {
    // 只有 4 根等距线（弦距 25）：推断路径不能把它标成 staff（G11）。
    const GrayImage gray = tab_only_page();
    std::vector<PurifyWarning> warnings;
    const auto systems =
        build_systems(gray, std::span<const RowKind>{}, SystemLayoutParams{}, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    CHECK(system.layout_inferred);
    REQUIRE(system.rows.size() == 1);
    CHECK(system.rows[0].kind == RowKind::kTab);
    CHECK(system.rows[0].lines.size() == 4);
    CHECK(system.deg_estimated);
    // 弦距 25 / 1.5 = 16.666…，四舍五入到 0.1 → 16.7。
    CHECK(system.deg == Catch::Approx(16.7f));
}


