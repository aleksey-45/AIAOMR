// 去斜救回用的边带伪影剥离：只剥“与帧边界连通且含 >=250px 实心暗游程”的连通域
// （旋转填边黑楔/标题条/播放器底栏），保留不触边的乐谱细线、触边但细的乐谱笔画。
#include "catch_amalgamated.hpp"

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

} // namespace

TEST_CASE("strip_border_dark_artifacts: 只剥触边实心厚块，保留乐谱细线与触边细笔画",
          "[purify][video][cleanup]") {
    // 320x300：可放 >=250px 的实心水平/竖直游程。
    common::Image image = blank_rgb(320, 300);
    paint(image, 0, 280, 0, 8);       // 顶部标题条（触顶，水平实心游程 280）→ 剥
    paint(image, 312, 320, 40, 300);  // 右缘黑楔（触右/底，竖直实心游程 260）→ 剥
    paint(image, 20, 301, 120, 122);  // 不触边谱线（2px 厚）→ 保留
    paint(image, 300, 302, 0, 91);    // 触顶细竖笔画（游程 91）→ 保留
    paint(image, 0, 121, 200, 202);   // 触左细横笔画（游程 121）→ 保留
    paint(image, 200, 210, 250, 260); // 不触边小墨块 → 保留

    purify::Mask mask = purify::detail::make_mask(320, 300);

    const int stripped = purify::detail::strip_border_dark_artifacts(image, &mask);

    CHECK(stripped == 280 * 8 + 8 * 260);
    // 剥掉的区域：像素变白、mask 同步标记无证据。
    for (const auto& point :
         {std::pair{0, 0}, std::pair{279, 7}, std::pair{319, 40}, std::pair{312, 299}}) {
        CHECK_FALSE(dark(image, point.first, point.second));
        CHECK(mask.at(point.first, point.second) == 1);
    }
    // 保留的区域：墨迹不变、mask 仍为 0。
    for (const auto& point :
         {std::pair{20, 120}, std::pair{300, 120}, std::pair{300, 0}, std::pair{300, 90},
          std::pair{0, 200}, std::pair{120, 201}, std::pair{205, 255}}) {
        CHECK(dark(image, point.first, point.second));
        CHECK(mask.at(point.first, point.second) == 0);
    }
}

TEST_CASE("strip_border_dark_artifacts: 无实心触边暗区时不改动输入；缺 mask/尺寸不符安全",
          "[purify][video][cleanup]") {
    common::Image image = blank_rgb(320, 300);
    paint(image, 20, 301, 120, 122); // 不触边谱线
    paint(image, 300, 302, 0, 91);   // 触顶细竖笔画
    paint(image, 0, 121, 200, 202);  // 触左细横笔画
    const std::vector<uint8_t> before = image.pixels;

    CHECK(purify::detail::strip_border_dark_artifacts(image, nullptr) == 0);
    CHECK(image.pixels == before);

    // mask 尺寸不符：不改 mask、仍可剥像素。
    common::Image with_bar = blank_rgb(320, 300);
    paint(with_bar, 0, 320, 0, 8);
    purify::Mask wrong = purify::detail::make_mask(10, 10);
    CHECK(purify::detail::strip_border_dark_artifacts(with_bar, &wrong) == 320 * 8);
    CHECK(wrong.bits == std::vector<uint8_t>(100, 0));
    common::Image empty;
    CHECK(purify::detail::strip_border_dark_artifacts(empty, nullptr) == 0);
}
