#include "catch_amalgamated.hpp"

#include <algorithm>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../system/detect.hpp"
#include "aiaomr/common/api.hpp"

namespace {

using aiaomr::purify::detail::detect_system_bands_by_spacing;
using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::SystemDetectParams;

GrayImage blank_page(int width, int height) {
    GrayImage gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return gray;
}

void paint_row(GrayImage& gray, int y) {
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = 0; x < gray.width; ++x) {
        gray.pixels[gray.index(x, y)] = 0;
    }
}

void paint_row_segment(GrayImage& gray, int y, int x0, int x1) {
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = std::max(0, x0); x < std::min(gray.width, x1); ++x) {
        gray.pixels[gray.index(x, y)] = 0;
    }
}

} // namespace

TEST_CASE("staff block: 端点 2 倍线距的杂线不并入 5 线 staff", "[purify][system][spacing]") {
    // 5 线 staff（线距 17）+ 4 线 TAB（弦距 26）+ staff 上方 2.06× 线距处一条杂线（梁边/UI 边）。
    // 旧实现按 block_gap=2.2s 把杂线并成 6 线 staff，hanabi contrast 的 staff 行因此错位。
    GrayImage page = blank_page(400, 320);
    for (const int y : {25, 60, 77, 94, 111, 128, 190, 216, 242, 268}) {
        paint_row(page, y);
    }
    const std::vector<aiaomr::purify::detail::SystemBand> bands =
        detect_system_bands_by_spacing(page, SystemDetectParams{});
    REQUIRE(bands.size() == 1);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].first_line_centers == std::vector<int>{60, 77, 94, 111, 128});
    CHECK(bands[0].tab_lines == 4);
    CHECK(bands[0].second_line_centers == std::vector<int>{190, 216, 242, 268});
}

TEST_CASE(
    "system bands: 单条 full-width staff 的 2+2 gap 抖动页仍与 TAB 成带（末条短系统另由残区补回）",
    "[purify][system][spacing]") {
    // 合成页复现“主 pass 只有一条 full-width 5 线 staff + 4 线 TAB；页尾短系统只有 ~38% 页宽”
    // 的几何：staff gap 20/19/19/20（2+2），TAB 29/29/29（各 3 次）。旧实现把上系统判成
    // TAB-only（staff_lines=0）；修复后两条都应为 staff+TAB。
    GrayImage page = blank_page(400, 1000);
    for (const int y : {49, 69, 88, 107, 127, 205, 234, 263, 292}) {
        paint_row(page, y);
    }
    for (const int y : {435, 455, 474, 494, 513, 591, 620, 649, 678}) {
        paint_row_segment(page, y, 0, 150);
    }
    const std::vector<aiaomr::purify::detail::SystemBand> bands =
        detect_system_bands_by_spacing(page, SystemDetectParams{});
    REQUIRE(bands.size() == 2);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].tab_lines == 4);
    CHECK(bands[0].first_line_centers == std::vector<int>{49, 69, 88, 107, 127});
    CHECK(bands[0].second_line_centers == std::vector<int>{205, 234, 263, 292});
    CHECK(bands[1].staff_lines == 5);
    CHECK(bands[1].tab_lines == 4);
    CHECK(bands[1].first_line_centers == std::vector<int>{435, 455, 474, 494, 513});
    CHECK(bands[1].second_line_centers == std::vector<int>{591, 620, 649, 678});
}

TEST_CASE("system bands: σ15@1.40 形态的 7 行 staff 合成页产出 5 行 staff + 4 线 TAB",
          "[purify][system][spacing]") {
    // 合成页复现：顶带 [5,15] 假线被线行检测并入真 staff [61,85,108,133,156]（gap 46>1.6×23.5）。
    // 修复前 bands[0].staff_lines==7 → measure rest 因 staff_lines!=5 abstain；修复后为 5 行且
    // 行线中心正好是真 5 线（band 的 first_line 也从 5 回到 61）。
    GrayImage page = blank_page(400, 500);
    for (const int y : {5, 15, 61, 85, 108, 133, 156, 265, 300, 336, 372}) {
        paint_row(page, y);
    }
    const std::vector<aiaomr::purify::detail::SystemBand> bands =
        detect_system_bands_by_spacing(page, SystemDetectParams{});
    REQUIRE(bands.size() == 1);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].first_line == 61);
    CHECK(bands[0].first_line_centers == std::vector<int>{61, 85, 108, 133, 156});
    CHECK(bands[0].tab_lines == 4);
    CHECK(bands[0].second_line_centers == std::vector<int>{265, 300, 336, 372});
}
