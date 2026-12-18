// 共享竖线证据 producer：行模式（barline_xs/对齐）与系统带完整度共用的 barline_centers
// 判据边界（列覆盖率/像素阈值/粗块排除/窗口夹取）。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <vector>

#include "aiaomr/purify/api.hpp"

#include "../../internal/image_ops.hpp"
#include "../../stitch/system_internal.hpp"

namespace purify = aiaomr::purify;

namespace {

purify::detail::GrayImage blank_gray(int width, int height) {
    purify::detail::GrayImage gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return gray;
}

void paint_column(purify::detail::GrayImage& gray, int x0, int x1, int y0, int y1,
                  uint8_t value = 0) {
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            gray.pixels[gray.index(x, y)] = value;
        }
    }
}

void paint_row(purify::detail::GrayImage& gray, int y, uint8_t value) {
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = 0; x < gray.width; ++x) {
        gray.pixels[gray.index(x, y)] = value;
    }
}

} // namespace

TEST_CASE("barline_centers: 列覆盖率/像素阈值/粗块排除/取段中点", "[purify][stitch][barline]") {
    purify::detail::GrayImage gray = blank_gray(64, 24);
    paint_column(gray, 5, 6, 0, 20, 169);   // 169 < 170 算暗，20/20 → 中心 5
    paint_column(gray, 10, 13, 0, 20);      // 3px 宽 → 中心 11
    paint_column(gray, 15, 16, 0, 20, 170); // 170 不算暗
    paint_column(gray, 20, 22, 0, 24);      // 2px 宽 → 中心 20
    paint_column(gray, 30, 37, 0, 24);      // 7px 宽粗块不算小节线
    paint_column(gray, 43, 46, 0, 17);      // 17/20 = 85% 恰好过闸 → 中心 44
    paint_column(gray, 50, 53, 0, 16);      // 16/20 = 80% 不过闸

    const std::vector<int> centers = purify::detail::barline_centers(gray, 0, 20);
    CHECK(centers == std::vector<int>{5, 11, 20, 44});
}

TEST_CASE("barline_centers: 窗口不足 8 行返回空、y 越界夹取、空图返回空",
          "[purify][stitch][barline]") {
    purify::detail::GrayImage gray = blank_gray(64, 24);
    paint_column(gray, 10, 13, 0, 20);
    paint_column(gray, 20, 22, 0, 24);

    CHECK(purify::detail::barline_centers(gray, 0, 7).empty());
    CHECK(purify::detail::barline_centers(gray, 20, 20).empty());
    // y0<0 夹到 0：20 行窗口内 10..13 仍为 100%，20..22 为 100%。
    CHECK(purify::detail::barline_centers(gray, -5, 20) == std::vector<int>{11, 20});
    // y1 超过图高夹到 24：10..13 只占 20/24 = 83% 被排除，20..22 满列保留。
    CHECK(purify::detail::barline_centers(gray, 0, 100) == std::vector<int>{20});

    purify::detail::GrayImage empty;
    CHECK(purify::detail::barline_centers(empty, 0, 20).empty());
    CHECK(purify::detail::barline_centers(blank_gray(10, 10), 0, 10).empty());
}

TEST_CASE("seam projection: 线内小断口容差由观察到的线厚导出", "[purify][stitch][projection]") {
    purify::detail::GrayImage gray = blank_gray(100, 40);
    // 两根 5 行厚的线，中间隔 4 行断口；典型线厚 5 → 断口 4 仍并成同一根（旧固定 3px 会拆开）。
    for (const int y : {10, 11, 12, 13, 14, 19, 20, 21, 22, 23}) {
        paint_row(gray, y, 0);
    }
    CHECK(purify::detail::line_centers(gray, 0, 40) == std::vector<int>{16});
}
