#include "catch_amalgamated.hpp"

#include <algorithm>
#include <span>
#include <vector>

#include "assertions.hpp"

#include "aiaomr/common/row_spec.hpp"

#include "../../internal/image_ops.hpp"
#include "../../system/layout.hpp"

namespace {

namespace common = aiaomr::common;
using aiaomr::common::RowKind;
using aiaomr::purify::PurifyWarning;
using aiaomr::purify::ScoreSystem;
using aiaomr::purify::detail::build_systems;
using aiaomr::purify::detail::detect_system_bands;
using aiaomr::purify::detail::detect_system_bands_by_spacing;
using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::SystemBand;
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

void paint_lines(GrayImage& gray, int top, int count, int spacing) {
    for (int line = 0; line < count; ++line) {
        paint_line(gray, top + line * spacing);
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

// 400x(570 起)：N 个 staff 块（线距 20、块间距 90=4.5s）+ TAB（弦距 30、staff→TAB 80=4s）。
GrayImage multi_staff_tab_page(int staff_count) {
    const int tab_top = 220 + (staff_count - 1) * 170;
    GrayImage gray = blank(400, tab_top + 180);
    for (int staff = 0; staff < staff_count; ++staff) {
        paint_lines(gray, 60 + staff * 170, 5, 20);
    }
    paint_lines(gray, tab_top, 4, 30);
    return gray;
}

// 400xH：systems×staffs_per_system 个五线 staff（线距 12、块高 48），system 内块间距 46、
// system 间 inter_gap。
GrayImage no_tab_page(int staffs_per_system, int systems, int inter_gap) {
    std::vector<int> tops;
    int top = 120;
    for (int system = 0; system < systems; ++system) {
        for (int staff = 0; staff < staffs_per_system; ++staff) {
            tops.push_back(top);
            const bool last_staff = staff + 1 == staffs_per_system;
            top += 48 + (last_staff && system + 1 < systems ? inter_gap : 46);
        }
    }
    GrayImage gray = blank(400, tops.back() + 148);
    for (const int staff_top : tops) {
        paint_lines(gray, staff_top, 5, 12);
    }
    return gray;
}

// 1000×2350：4 条全宽 staff 系统 + 页底第 5 条只占 58% 页宽的纯 staff 短系统（只有 5 线，
// 没有 TAB）；纯 staff 页的末行本来就是 staff-only，残区短带不能按“必须含 TAB”丢掉。
GrayImage short_bottom_staff_only_page() {
    GrayImage gray = blank(1000, 2350);
    for (int system = 0; system < 4; ++system) {
        const int base = 60 + system * 450;
        for (const int offset : {0, 29, 59, 88, 118}) {
            paint_line(gray, base + offset);
        }
    }
    const int base = 1860;
    for (const int offset : {0, 29, 59, 88, 118}) {
        paint_line_span(gray, base + offset, 0, 580);
    }
    return gray;
}

// 400x2050：3 条 2-staff 系统（staff 线距 30、高音→低音 131、系统间 325），第 3 条高音谱表
// 顶线上方多出 2 根行心距 7 px 的横梁行（距顶线 30 px，被 2.2s 块距并进同一块）。
// 与 Dancing Line page1 末系统同构：7 行块曾被当 oversized 单独成带，声明 K=2 的纯 staff 页
// 可用块数变奇数（5）而退回间距分组，前 3 条系统并成一条并丢 row。
GrayImage beam_rows_above_staff_page() {
    constexpr int kSpacing = 30;
    constexpr int kStaffSpan = 4 * kSpacing;
    constexpr int kStaffGap = 131;
    constexpr int kSystemGap = 325;
    constexpr int kBeamGap = 7;
    GrayImage gray = blank(400, 2050);
    int top = 120;
    for (int system = 0; system < 3; ++system) {
        if (system == 2) {
            paint_lines(gray, top - kSpacing - kBeamGap, 2, kBeamGap);
        }
        paint_lines(gray, top, 5, kSpacing);
        paint_lines(gray, top + kStaffSpan + kStaffGap, 5, kSpacing);
        top += kStaffSpan + kStaffGap + kStaffSpan + kSystemGap;
    }
    return gray;
}

std::vector<ScoreSystem> layout(const GrayImage& gray, std::vector<RowKind> declared,
                                std::vector<PurifyWarning>& warnings) {
    auto systems =
        build_systems(gray, common::row_plan_from_kinds(declared), SystemLayoutParams{}, warnings);
    REQUIRE(systems.ok());
    return systems.take();
}

std::vector<ScoreSystem> infer_layout(const GrayImage& gray, std::vector<PurifyWarning>& warnings) {
    auto systems = build_systems(gray, common::RowPlan{}, SystemLayoutParams{}, warnings);
    REQUIRE(systems.ok());
    return systems.take();
}

std::vector<RowKind> staff_rows(int count, bool tab) {
    std::vector<RowKind> rows(static_cast<std::size_t>(count), RowKind::kStaff);
    if (tab) {
        rows.push_back(RowKind::kTab);
    }
    return rows;
}

bool has_warning(const std::vector<PurifyWarning>& warnings, const char* code) {
    return aiaomr::test_support::has_warning_code(warnings, code);
}

// 推断/声明路径共同的完整系统结构：staff 5 线 + TAB（可指定缺线数）。
void check_full_rows(const ScoreSystem& system, std::size_t tab_lines = 4) {
    REQUIRE(system.rows.size() == 2);
    CHECK(system.rows[0].kind == RowKind::kStaff);
    CHECK(system.rows[0].lines.size() == 5);
    CHECK(system.rows[1].kind == RowKind::kTab);
    CHECK(system.rows[1].lines.size() == tab_lines);
}

} // namespace

TEST_CASE("system layout: 空声明按 staff+tab 推断", "[purify][system][layout]") {
    const GrayImage gray = staff_tab_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = infer_layout(gray, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    CHECK(system.layout_inferred);
    check_full_rows(system);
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

TEST_CASE("system layout: 缺行保留 band 并报 declared_row_mismatch", "[purify][system][layout]") {
    const GrayImage gray = tab_only_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, {RowKind::kStaff, RowKind::kTab}, warnings);
    REQUIRE(systems.size() == 1);
    const ScoreSystem& system = systems[0];
    // 4 线块是 TAB 类型证据：声明 staff 匹配不上（missing），声明的 tab 命中原块。
    REQUIRE(system.rows.size() == 1);
    CHECK(system.rows[0].kind == RowKind::kTab);
    CHECK(system.rows[0].lines.size() == 4);
    REQUIRE(system.missing_rows.size() == 1);
    CHECK(system.missing_rows[0] == RowKind::kStaff);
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

TEST_CASE("system layout: 拼接页按线距自适应得到 4 条系统", "[purify][system][layout]") {
    const GrayImage gray = stitched_page();
    std::vector<PurifyWarning> warnings;
    // 推断路径：旧的比例阈值会把这 4 条系统并成 2 条（staff/TAB 并块）。
    const auto inferred = infer_layout(gray, warnings);
    REQUIRE(inferred.size() == 4);
    for (const ScoreSystem& system : inferred) {
        CHECK(system.layout_inferred);
        check_full_rows(system);
        CHECK(system.deg == Catch::Approx(13.0f));
    }
    // 严格路径：声明 staff,tab 时每个系统都要能按声明配对，不能全落进 missing_rows。
    std::vector<PurifyWarning> declared_warnings;
    const auto declared = layout(gray, {RowKind::kStaff, RowKind::kTab}, declared_warnings);
    REQUIRE(declared.size() == 4);
    for (const ScoreSystem& system : declared) {
        CHECK(system.missing_rows.empty());
        check_full_rows(system);
    }
    CHECK_FALSE(
        aiaomr::test_support::has_warning_code(declared_warnings, "declared_rows_not_found"));
}

TEST_CASE("system layout: 页底短系统在线距交替时仍成带", "[purify][system][layout]") {
    // 修复前残区局部间距被估成 37：TAB 44/37≈1.20 落进 staff 容差（|ratio-1|≤0.25），
    // 整条末行因缺 TAB 被丢，只剩 4 条全宽系统。
    const GrayImage gray = short_bottom_band_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = infer_layout(gray, warnings);
    REQUIRE(systems.size() == 5);
    for (const ScoreSystem& system : systems) {
        CHECK(system.layout_inferred);
        check_full_rows(system);
    }
    const ScoreSystem& last = systems.back();
    CHECK(last.rows[0].lines == std::vector<float>{1860.0f, 1889.0f, 1919.0f, 1948.0f, 1978.0f});
    CHECK(last.rows[1].lines == std::vector<float>{2100.0f, 2144.0f, 2189.0f, 2233.0f});
    CHECK(last.deg == Catch::Approx(29.5f));
    CHECK_FALSE(last.clipped_bottom);
}

TEST_CASE("system layout: 纯 staff 页的页底短系统（仅 5 线无 TAB）仍成带",
          "[purify][system][layout]") {
    // 只声明 staff：页底短系统只有 5 线、没有 TAB。修复前残区带因 tab_lines=0 被当页脚残线
    // 丢弃，整页少最后一条 system；纯 staff 页（gallery_without_tab page3 bars85-88）同构。
    const GrayImage gray = short_bottom_staff_only_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, {RowKind::kStaff}, warnings);
    REQUIRE(systems.size() == 5);
    for (const ScoreSystem& system : systems) {
        REQUIRE(system.rows.size() == 1);
        CHECK(system.rows[0].kind == RowKind::kStaff);
        CHECK(system.rows[0].lines.size() == 5);
    }
    const ScoreSystem& last = systems.back();
    CHECK(last.rows[0].lines == std::vector<float>{1860.0f, 1889.0f, 1919.0f, 1948.0f, 1978.0f});
}

TEST_CASE("system layout: 紧邻系统（间隔 45 px）不被误并", "[purify][system][layout]") {
    const GrayImage gray = tight_systems_page();
    std::vector<PurifyWarning> warnings;
    const auto inferred = infer_layout(gray, warnings);
    REQUIRE(inferred.size() == 3);
    for (const ScoreSystem& system : inferred) {
        check_full_rows(system);
        CHECK(system.deg == Catch::Approx(15.0f));
    }
    std::vector<PurifyWarning> declared_warnings;
    const auto declared = layout(gray, {RowKind::kStaff, RowKind::kTab}, declared_warnings);
    REQUIRE(declared.size() == 3);
    for (const ScoreSystem& system : declared) {
        CHECK(system.missing_rows.empty());
        check_full_rows(system);
    }
}

TEST_CASE("system layout: 缺一根 TAB 弦仍拼成一块 TAB", "[purify][system][layout]") {
    const GrayImage gray = missing_tab_string_page();
    std::vector<PurifyWarning> warnings;
    const auto inferred = infer_layout(gray, warnings);
    REQUIRE(inferred.size() == 1);
    const ScoreSystem& system = inferred[0];
    check_full_rows(system, 3);
    CHECK(system.deg == Catch::Approx(13.0f));
    std::vector<PurifyWarning> declared_warnings;
    const auto declared = layout(gray, {RowKind::kStaff, RowKind::kTab}, declared_warnings);
    REQUIRE(declared.size() == 1);
    CHECK(declared[0].missing_rows.empty());
    check_full_rows(declared[0], 3);
}

TEST_CASE("system layout: TAB-only 页推断为 tab 行", "[purify][system][layout]") {
    // 只有 4 根等距线（弦距 25）：推断路径不能把它标成 staff（G11）。
    const GrayImage gray = tab_only_page();
    std::vector<PurifyWarning> warnings;
    const auto systems = infer_layout(gray, warnings);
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

TEST_CASE("system band: 1 staff + 1 TAB 保持旧两槽与块类型", "[purify][system][band]") {
    const GrayImage gray = staff_tab_page();
    const auto bands = detect_system_bands_by_spacing(gray);
    REQUIRE(bands.size() == 1);
    const SystemBand& band = bands[0];
    REQUIRE(band.blocks.size() == 2);
    CHECK(band.blocks[0].kind == RowKind::kStaff);
    CHECK(band.blocks[0].centers == std::vector<int>{60, 80, 100, 120, 140});
    CHECK(band.blocks[1].kind == RowKind::kTab);
    CHECK(band.blocks[1].centers == std::vector<int>{230, 260, 290, 320});
    CHECK(band.first_line_centers == band.blocks[0].centers);
    CHECK(band.second_line_centers == band.blocks[1].centers);
    CHECK(band.staff_lines == 5);
    CHECK(band.tab_lines == 4);
    // V/scan 页高比例路径同样填 blocks，且与旧两槽一致。
    const auto scan = detect_system_bands(gray);
    REQUIRE(scan.size() == 1);
    REQUIRE(scan[0].blocks.size() == 2);
    CHECK(scan[0].blocks[0].kind == RowKind::kStaff);
    CHECK(scan[0].blocks[1].kind == RowKind::kTab);
    CHECK(scan[0].first_line_centers == band.first_line_centers);
    CHECK(scan[0].second_line_centers == band.second_line_centers);
}

TEST_CASE("system band: N 个 staff 块 + TAB 合成一条系统", "[purify][system][band]") {
    for (const int staff_count : {2, 3}) {
        INFO("staff_count=" << staff_count);
        const GrayImage gray = multi_staff_tab_page(staff_count);
        const auto bands = detect_system_bands_by_spacing(gray);
        REQUIRE(bands.size() == 1);
        const SystemBand& band = bands[0];
        REQUIRE(band.blocks.size() == static_cast<std::size_t>(staff_count + 1));
        for (int index = 0; index < staff_count; ++index) {
            CHECK(band.blocks[static_cast<std::size_t>(index)].kind == RowKind::kStaff);
            CHECK(band.blocks[static_cast<std::size_t>(index)].centers.size() == 5);
        }
        CHECK(band.blocks.back().kind == RowKind::kTab);
        CHECK(band.blocks.back().centers.size() == 4);
        CHECK(band.first_line_centers == band.blocks.front().centers);
        CHECK(band.second_line_centers == band.blocks.back().centers);
        CHECK((band.staff_lines == 5 && band.tab_lines == 4));
        // 推断路径：N 个 kStaff + 1 个 kTab，deg 仍取首条 staff 的线距。
        std::vector<PurifyWarning> warnings;
        const auto inferred = infer_layout(gray, warnings);
        REQUIRE(inferred.size() == 1);
        CHECK(inferred[0].deg == Catch::Approx(20.0f));
        REQUIRE(inferred[0].rows.size() == static_cast<std::size_t>(staff_count + 1));
        for (int index = 0; index < staff_count; ++index) {
            CHECK(inferred[0].rows[static_cast<std::size_t>(index)].kind == RowKind::kStaff);
            CHECK(inferred[0].rows[static_cast<std::size_t>(index)].lines.size() == 5);
        }
        CHECK(inferred[0].rows.back().kind == RowKind::kTab);
        CHECK(inferred[0].rows.back().lines.size() == 4);
        // 声明路径：staff×N + tab 逐块匹配，无缺行/无未声明块。
        std::vector<PurifyWarning> declared_warnings;
        const auto declared = layout(gray, staff_rows(staff_count, true), declared_warnings);
        REQUIRE(declared.size() == 1);
        REQUIRE(declared[0].rows.size() == static_cast<std::size_t>(staff_count + 1));
        CHECK(declared[0].missing_rows.empty());
        CHECK_FALSE(has_warning(declared_warnings, "undeclared_row_dropped"));
        CHECK_FALSE(has_warning(declared_warnings, "no_tab_row_grouping_ambiguous"));
    }
}

TEST_CASE("system band: 无 TAB 页按声明 staff 数或间距分组", "[purify][system][band]") {
    // 11 个 staff 无 TAB：无声明时按间距（相邻块 46 px < 20s）并成一条 11 行系统。
    const GrayImage one = no_tab_page(11, 1, 0);
    const auto one_bands = detect_system_bands_by_spacing(one);
    REQUIRE(one_bands.size() == 1);
    REQUIRE(one_bands[0].blocks.size() == 11);
    for (const auto& block : one_bands[0].blocks) {
        CHECK(block.kind == RowKind::kStaff);
    }
    std::vector<PurifyWarning> inferred_warnings;
    const auto inferred = layout(one, {}, inferred_warnings);
    REQUIRE(inferred.size() == 1);
    REQUIRE(inferred[0].rows.size() == 11);
    CHECK(inferred[0].deg == Catch::Approx(12.0f));
    CHECK_FALSE(has_warning(inferred_warnings, "no_tab_row_grouping_ambiguous"));
    // 纯 staff 声明 11 行 → 1 条系统；没有 undeclared / mismatch / 歧义 warning。
    std::vector<PurifyWarning> declared_warnings;
    const auto declared = layout(one, staff_rows(11, false), declared_warnings);
    REQUIRE(declared.size() == 1);
    REQUIRE(declared[0].rows.size() == 11);
    CHECK(declared[0].missing_rows.empty());
    CHECK_FALSE(has_warning(declared_warnings, "no_tab_row_grouping_ambiguous"));
    CHECK_FALSE(has_warning(declared_warnings, "undeclared_row_dropped"));
}

TEST_CASE("system band: 无 TAB 的 2×11 两系统与声明不整除的歧义", "[purify][system][band]") {
    // 系统间距 300 px（25s）> 20s：无声明时按间距分成 2 条 11 行系统。
    const GrayImage spaced = no_tab_page(11, 2, 300);
    std::vector<PurifyWarning> gap_warnings;
    const auto gap_systems = layout(spaced, {}, gap_warnings);
    REQUIRE(gap_systems.size() == 2);
    CHECK((gap_systems[0].rows.size() == 11 && gap_systems[1].rows.size() == 11));
    // 系统间距只有 46 px：无声明会并成一条 22 行系统；声明 11 行时按声明切成 2×11。
    const GrayImage tight = no_tab_page(11, 2, 46);
    std::vector<PurifyWarning> tight_warnings;
    const auto tight_inferred = layout(tight, {}, tight_warnings);
    REQUIRE(tight_inferred.size() == 1);
    CHECK(tight_inferred[0].rows.size() == 22);
    std::vector<PurifyWarning> split_warnings;
    const auto split = layout(tight, staff_rows(11, false), split_warnings);
    REQUIRE(split.size() == 2);
    for (const ScoreSystem& system : split) {
        CHECK(system.rows.size() == 11);
        CHECK(system.missing_rows.empty());
    }
    CHECK_FALSE(has_warning(split_warnings, "no_tab_row_grouping_ambiguous"));
    CHECK_FALSE(has_warning(split_warnings, "undeclared_row_dropped"));
    // 13 个 staff 块声明 11 行：不整除 → 不硬切，按间距分组并显式报歧义 + 未声明块丢弃。
    const GrayImage thirteen = no_tab_page(13, 1, 0);
    std::vector<PurifyWarning> ambiguous_warnings;
    const auto ambiguous = layout(thirteen, staff_rows(11, false), ambiguous_warnings);
    REQUIRE(ambiguous.size() == 1);
    REQUIRE(ambiguous[0].rows.size() == 11);
    CHECK(has_warning(ambiguous_warnings, "no_tab_row_grouping_ambiguous"));
    CHECK(has_warning(ambiguous_warnings, "undeclared_row_dropped"));
}

TEST_CASE("system band: 贴谱线的多横梁行不把 5 线 staff 变成 oversized 块",
          "[purify][system][band]") {
    const GrayImage gray = beam_rows_above_staff_page();
    aiaomr::purify::detail::SystemDetectParams detect;
    detect.declared_staff_rows = 2;
    const auto bands = detect_system_bands_by_spacing(gray, detect);
    REQUIRE(bands.size() == 3);
    for (const SystemBand& band : bands) {
        REQUIRE(band.blocks.size() == 2);
        for (const auto& block : band.blocks) {
            CHECK(block.kind == RowKind::kStaff);
            CHECK(block.centers.size() == 5);
        }
    }
    // 第三系统高音谱表保留 5 根谱线；两根梁行 [1475,1482] 被剔除，不混进 row.lines。
    CHECK(bands[2].blocks[0].centers == std::vector<int>{1512, 1542, 1572, 1602, 1632});

    std::vector<PurifyWarning> warnings;
    const auto systems = layout(gray, staff_rows(2, false), warnings);
    REQUIRE(systems.size() == 3);
    for (const ScoreSystem& system : systems) {
        REQUIRE(system.rows.size() == 2);
        CHECK(system.rows[0].lines.size() == 5);
        CHECK(system.rows[1].lines.size() == 5);
        CHECK(system.missing_rows.empty());
    }
    CHECK(systems[2].rows[0].lines ==
          std::vector<float>{1512.0f, 1542.0f, 1572.0f, 1602.0f, 1632.0f});
    CHECK(systems[2].rows[1].lines ==
          std::vector<float>{1763.0f, 1793.0f, 1823.0f, 1853.0f, 1883.0f});
    CHECK_FALSE(has_warning(warnings, "declared_rows_not_found"));
    CHECK_FALSE(has_warning(warnings, "declared_row_mismatch"));
    CHECK_FALSE(has_warning(warnings, "undeclared_row_dropped"));
    CHECK_FALSE(has_warning(warnings, "no_tab_row_grouping_ambiguous"));
}
