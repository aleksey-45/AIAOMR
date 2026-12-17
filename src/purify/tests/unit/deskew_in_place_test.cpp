// raw-deskew-before-clean 的不扩边转正：与 rotate_to_level 同核（白底双三次）但保持画布尺寸与
// 坐标（同中心不扩边），使“整帧不扩边旋转出来的倾斜帧”反向转正后内容回到原像素栅格。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

#include "../../deskew/rotate.hpp"

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;

namespace {

common::Image colored_page(int width, int height, uint8_t r, uint8_t g, uint8_t b) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = r;
            pixel[1] = g;
            pixel[2] = b;
        }
    }
    return image;
}

void paint_dark(common::Image& image, int x0, int x1, int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = 0;
            pixel[1] = 0;
            pixel[2] = 0;
        }
    }
}

} // namespace

TEST_CASE("rotate_to_level_in_place: 同尺寸同中心转正、外露角填白、输入不变",
          "[purify][deskew][rotation]") {
    common::Image image = colored_page(640, 400, 210, 220, 230);
    paint_dark(image, 40, 600, 196, 199); // 长横条（模拟谱线/内容）
    paint_dark(image, 318, 321, 60, 340); // 过中心的 3px 竖条
    const std::vector<uint8_t> before = image.pixels;

    const auto zero = purify::detail::rotate_to_level_in_place(image, 0.0);
    REQUIRE(zero.ok());
    CHECK(zero.value().width == 640);
    CHECK(zero.value().height == 400);
    CHECK(zero.value().channels == 3);
    CHECK(zero.value().pixels == before);

    const auto rotated = purify::detail::rotate_to_level_in_place(image, 2.0);
    REQUIRE(rotated.ok());
    // 不扩边：画布尺寸与输入一致（对照 rotate_to_level 会扩成外接框）。
    CHECK(rotated.value().width == 640);
    CHECK(rotated.value().height == 400);
    CHECK(rotated.value().channels == 3);
    CHECK(image.pixels == before);
    // 外露角由白底填充（原背景是彩色的非白）；中心附近竖条仍在。
    const uint8_t* corner = rotated.value().pixel(0, 0);
    CHECK(corner[0] == 255);
    CHECK(corner[1] == 255);
    CHECK(corner[2] == 255);
    CHECK(common::luma_rgb(rotated.value().pixel(320, 200), 3) < 80);

    const auto expanded = purify::detail::rotate_to_level(image, 2.0);
    REQUIRE(expanded.ok());
    CHECK(expanded.value().width > 640);
    CHECK(expanded.value().height > 400);
}

TEST_CASE("rotate_to_level_in_place: 非法/空图返回错误", "[purify][deskew][rotation]") {
    common::Image empty;
    const auto failed = purify::detail::rotate_to_level_in_place(empty, 2.0);
    CHECK_FALSE(failed.ok());

    common::Image bad = colored_page(20, 20, 255, 255, 255);
    bad.pixels.pop_back();
    CHECK_FALSE(purify::detail::rotate_to_level_in_place(bad, -2.0).ok());
}
