// 去斜救回用的边带伪影剥离：只剥“与帧边界连通且含 >= 页长边 10% 实心暗游程”的连通域
// （旋转填边黑楔/标题条/播放器底栏）及其封闭孔洞（黑条里的浅色标题字形），保留不触边的
// 乐谱细线、触边但相对细的乐谱笔画。阈值按页长边比例，0.7/1.4/2.0 缩放后伪影与细笔画
// 同比例缩放，判定保持稳定。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

#include "../../mask/overlay.hpp"
#include "../../video/internal.hpp"

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;

namespace {

common::Image blank_rgb(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * height * 3, 255);
    return image;
}

void paint(common::Image& image, int x0, int x1, int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = 0;
            pixel[1] = 0;
            pixel[2] = 0;
        }
    }
}

bool dark(const common::Image& image, int x, int y) {
    return common::luma_rgb(image.pixel(x, y), image.channels) < 128;
}

// 按 640x400 基准的 0.5x/0.7x/1.0x/1.4x/2.0x 构造同一版式：实心伪影与细笔画同比例缩放。
struct Layout {
    int width;
    int height;
    int bar_h;
    int wedge_w;
    int wedge_top;
    int stroke_len;
    int horizontal_len;
};

Layout scaled_layout(double factor) {
    const auto scaled = [factor](int value) {
        return std::max(2, static_cast<int>(static_cast<double>(value) * factor + 0.5));
    };
    Layout layout;
    layout.width = scaled(640);
    layout.height = scaled(400);
    layout.bar_h = scaled(8);
    layout.wedge_w = scaled(16);
    layout.wedge_top = scaled(40);
    layout.stroke_len = scaled(30);
    layout.horizontal_len = scaled(30);
    return layout;
}

} // namespace

TEST_CASE("strip_border_dark_artifacts: 只剥触边实心厚块，保留乐谱细线与触边细笔画",
          "[purify][video][cleanup]") {
    // 640x400 长边 640 → 实心游程门 = 64。触边长游程 560/360 远超门；触边细笔画 30 保留。
    common::Image image = blank_rgb(640, 400);
    paint(image, 0, 560, 0, 8);       // 顶部标题条（触顶，水平游程 560）→ 剥
    paint(image, 624, 640, 40, 400);  // 右缘黑楔（触右/底，竖直游程 360）→ 剥
    paint(image, 20, 601, 160, 162);  // 不触边谱线（2px 厚）→ 保留
    paint(image, 600, 602, 0, 30);    // 触顶细竖笔画（游程 30 < 64）→ 保留
    paint(image, 0, 30, 300, 302);    // 触左细横笔画（游程 30 < 64）→ 保留
    paint(image, 200, 210, 330, 340); // 不触边小墨块 → 保留

    purify::Mask mask = purify::detail::make_mask(640, 400);

    const int stripped = purify::detail::strip_border_dark_artifacts(image, &mask);

    CHECK(stripped == 560 * 8 + 16 * 360);
    // 剥掉的区域：像素变白、mask 同步标记无证据。
    for (const auto& point :
         {std::pair{0, 0}, std::pair{559, 7}, std::pair{639, 40}, std::pair{624, 399}}) {
        CHECK_FALSE(dark(image, point.first, point.second));
        CHECK(mask.at(point.first, point.second) == 1);
    }
    // 保留的区域：墨迹不变、mask 仍为 0。
    for (const auto& point :
         {std::pair{20, 160}, std::pair{600, 20}, std::pair{600, 0}, std::pair{600, 29},
          std::pair{0, 300}, std::pair{29, 301}, std::pair{205, 335}}) {
        CHECK(dark(image, point.first, point.second));
        CHECK(mask.at(point.first, point.second) == 0);
    }
}

TEST_CASE("strip_border_dark_artifacts: 伪影/细笔画判定随页长边缩放（0.5/0.7/1.0/1.4/2.0）",
          "[purify][video][cleanup]") {
    for (const double factor : {0.5, 0.7, 1.0, 1.4, 2.0}) {
        const Layout layout = scaled_layout(factor);
        common::Image image = blank_rgb(layout.width, layout.height);
        paint(image, 0, layout.width - layout.wedge_w, 0, layout.bar_h);
        paint(image, layout.width - layout.wedge_w, layout.width, layout.wedge_top, layout.height);
        paint(image, 10, layout.width - 40, layout.height / 2,
              layout.height / 2 + 2); // 不触边谱线
        paint(image, 100, 102, layout.height - layout.stroke_len,
              layout.height); // 触底细竖笔画
        paint(image, 0, layout.horizontal_len, layout.height - 40, layout.height - 38);
        const int expected = (layout.width - layout.wedge_w) * layout.bar_h +
                             layout.wedge_w * (layout.height - layout.wedge_top);

        purify::Mask mask = purify::detail::make_mask(layout.width, layout.height);
        const int stripped = purify::detail::strip_border_dark_artifacts(image, &mask);
        CAPTURE(factor, layout.width, layout.height, expected, stripped);
        CHECK(stripped == expected);
        CHECK_FALSE(dark(image, layout.width - 1, layout.height - 1));
        CHECK(dark(image, 101, layout.height - 1));
        CHECK(dark(image, layout.width / 4, layout.height / 2));
    }
}

TEST_CASE("strip_border_dark_artifacts: 同一 60px 触边竖条在小页剥、大页留（相对页长边）",
          "[purify][video][cleanup]") {
    // 400x300 长边 400 → 门 40；60px 竖条剥。640x400 长边 640 → 门 64；同 60px 竖条保留。
    common::Image small_page = blank_rgb(400, 300);
    paint(small_page, 392, 400, 0, 60);
    CHECK(purify::detail::strip_border_dark_artifacts(small_page, nullptr) == 8 * 60);

    common::Image large_page = blank_rgb(640, 400);
    paint(large_page, 632, 640, 0, 60);
    CHECK(purify::detail::strip_border_dark_artifacts(large_page, nullptr) == 0);
    CHECK(dark(large_page, 635, 30));
}

TEST_CASE("strip_border_dark_artifacts: 无实心触边暗区时不改动输入；缺 mask/尺寸不符安全",
          "[purify][video][cleanup]") {
    common::Image image = blank_rgb(640, 400);
    paint(image, 20, 601, 160, 162); // 不触边谱线
    paint(image, 600, 602, 0, 30);   // 触顶细竖笔画
    paint(image, 0, 30, 300, 302);   // 触左细横笔画
    const std::vector<uint8_t> before = image.pixels;

    CHECK(purify::detail::strip_border_dark_artifacts(image, nullptr) == 0);
    CHECK(image.pixels == before);

    // mask 尺寸不符：不改 mask、仍可剥像素。
    common::Image with_bar = blank_rgb(640, 400);
    paint(with_bar, 0, 640, 0, 8);
    purify::Mask wrong = purify::detail::make_mask(10, 10);
    CHECK(purify::detail::strip_border_dark_artifacts(with_bar, &wrong) == 640 * 8);
    CHECK(wrong.bits == std::vector<uint8_t>(100, 0));
    common::Image empty;
    CHECK(purify::detail::strip_border_dark_artifacts(empty, nullptr) == 0);
}

TEST_CASE("strip_border_dark_artifacts: 黑条内封闭的浅色标题字形随黑条一并剥除，未包围的孔洞保留",
          "[purify][video][cleanup]") {
    common::Image image = blank_rgb(640, 400);
    paint(image, 0, 640, 0, 40); // 顶部标题条（触顶，水平游程 640 >= 64）→ 整条剥白
    // 黑条里的浅灰/白“标题字形”：不满足 dark<128，但被暗连通域完全围住 → 随黑条一起剥除。
    for (int y = 10; y < 30; ++y) {
        for (int x = 100; x < 140; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = 200;
            pixel[1] = 200;
            pixel[2] = 200;
        }
        for (int x = 200; x < 230; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = 255;
            pixel[1] = 255;
            pixel[2] = 255;
        }
    }
    // 页面内容：不触边的空心环（暗环 + 白芯）与不触边的浅灰块 → 不在 strip 内，保持原样。
    for (int x = 300; x < 340; ++x) {
        for (const int y : {200, 201, 238, 239}) {
            paint(image, x, x + 1, y, y + 1);
        }
    }
    for (int y = 202; y < 238; ++y) {
        paint(image, 300, 302, y, y + 1);
        paint(image, 338, 340, y, y + 1);
    }
    for (int y = 100; y < 110; ++y) {
        for (int x = 400; x < 430; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = 200;
            pixel[1] = 200;
            pixel[2] = 200;
        }
    }
    purify::Mask mask = purify::detail::make_mask(640, 400);
    const int stripped = purify::detail::strip_border_dark_artifacts(image, &mask);

    // 剥白计数 = 整条 640x40（含原来不是暗像素的字形孔洞）。
    CHECK(stripped == 640 * 40);
    for (const auto& point :
         {std::pair{120, 20}, std::pair{210, 20}, std::pair{0, 0}, std::pair{639, 39}}) {
        const uint8_t* pixel = image.pixel(point.first, point.second);
        CHECK(pixel[0] == 255);
        CHECK(pixel[2] == 255);
        CHECK(mask.at(point.first, point.second) == 1);
    }
    // 空心环内白芯没有被“孔洞填充”误伤；浅灰块与环仍是原值。
    CHECK(image.pixel(320, 220)[0] == 255);
    CHECK(mask.at(320, 220) == 0);
    CHECK(image.pixel(301, 220)[0] == 0);
    CHECK(image.pixel(415, 105)[0] == 200);
    CHECK(mask.at(415, 105) == 0);
}
