#include "catch_amalgamated.hpp"

#include <cmath>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../system/detect.hpp"

namespace {

using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::SystemDetectParams;
using aiaomr::purify::detail::detect_system_bands;
using aiaomr::purify::detail::detect_system_bands_by_spacing;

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

}  // namespace

TEST_CASE("system detect: 五线 + TAB 配成一条系统", "[purify][system]") {
    GrayImage gray = blank(400, 300);
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, 60 + line * 20);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(gray, 180 + line * 25);
    }
    const auto bands = detect_system_bands(gray, SystemDetectParams{});
    REQUIRE(bands.size() == 1);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].tab_lines == 4);
    // 上边 = 首线 - max(12, 2.5%×300=8) → 48；下边 = 末线 + max(8, 2%×300=6) → 263。
    CHECK(bands[0].y0 == 48);
    CHECK(bands[0].y1 == 263);
    CHECK(bands[0].first_line == 60);
}

TEST_CASE("system detect: 无长横线时为空", "[purify][system]") {
    const GrayImage gray = blank(200, 120);
    CHECK(detect_system_bands(gray, SystemDetectParams{}).empty());
}

TEST_CASE("system detect: 参数可收紧线行判据", "[purify][system]") {
    GrayImage gray = blank(400, 300);
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, 60 + line * 20);
    }
    // 线只画一半宽度：默认 35% 判据仍成立，90% 判据就不成立。
    for (int line = 0; line < 5; ++line) {
        for (int x = 200; x < 400; ++x) {
            gray.pixels[gray.index(x, 60 + line * 20)] = 255;
        }
    }
    CHECK(detect_system_bands(gray, SystemDetectParams{}).size() == 1);
    SystemDetectParams strict;
    strict.line_pixel_fraction = 0.90;
    CHECK(detect_system_bands(gray, strict).empty());
}

TEST_CASE("system detect: 长拼接页上自适应线距把 staff/TAB 分开", "[purify][system]") {
    // 400x3100：4 组 staff(5 线,13px)+TAB(4 线,20px)；staff→TAB 60、系统间 190。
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
    // 旧比例阈值（4%×3100=124、12%×3100=372）会把 staff/TAB 与相邻系统并块，
    // 这是 P2 在净化拼接页上系统数只有基线一半的失败模式。
    const auto legacy = detect_system_bands(gray, SystemDetectParams{});
    CHECK(legacy.size() < 4);
    // 结构判定路径按 s=13 分组（块 gap=2.2s=29），再按块内线距比例分 staff/TAB，
    // 得到 4 条 staff:5+tab:4 的带。
    const auto adaptive = detect_system_bands_by_spacing(gray, SystemDetectParams{});
    REQUIRE(adaptive.size() == 4);
    for (const auto& band : adaptive) {
        CHECK(band.staff_lines == 5);
        CHECK(band.tab_lines == 4);
    }
}

TEST_CASE("system detect: 结构判定处理紧邻系统、缺弦 TAB 与 TAB-only 页", "[purify][system]") {
    // 紧邻系统：3 条，staff 线距 15 / TAB 弦距 22 / staff→TAB 67，系统间隔只有 45 px。
    GrayImage tight = blank(400, 760);
    for (int system = 0; system < 3; ++system) {
        const int base = 60 + system * 238;
        for (int line = 0; line < 5; ++line) {
            paint_line(tight, base + line * 15);
        }
        for (int line = 0; line < 4; ++line) {
            paint_line(tight, base + 127 + line * 22);
        }
    }
    const auto tight_bands = detect_system_bands_by_spacing(tight, SystemDetectParams{});
    REQUIRE(tight_bands.size() == 3);
    for (const auto& band : tight_bands) {
        CHECK(band.staff_lines == 5);
        CHECK(band.tab_lines == 4);
    }

    // 缺一根 TAB 弦：2.2s 分组会切成 2+1，结构判定要拼回 3 线的同一块 TAB。
    GrayImage missing = blank(400, 400);
    for (int line = 0; line < 5; ++line) {
        paint_line(missing, 60 + line * 13);
    }
    paint_line(missing, 172);
    paint_line(missing, 192);
    paint_line(missing, 232);
    const auto missing_bands = detect_system_bands_by_spacing(missing, SystemDetectParams{});
    REQUIRE(missing_bands.size() == 1);
    CHECK(missing_bands[0].staff_lines == 5);
    CHECK(missing_bands[0].tab_lines == 3);

    // TAB-only 页：4 根等距线应落到 tab 槽（staff_lines=0），推断路径据此给 rows=[kTab]。
    GrayImage tab_only = blank(400, 300);
    for (int line = 0; line < 4; ++line) {
        paint_line(tab_only, 60 + line * 25);
    }
    const auto tab_bands = detect_system_bands_by_spacing(tab_only, SystemDetectParams{});
    REQUIRE(tab_bands.size() == 1);
    CHECK(tab_bands[0].staff_lines == 0);
    CHECK(tab_bands[0].tab_lines == 4);
}
