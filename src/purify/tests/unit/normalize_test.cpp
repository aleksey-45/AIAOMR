#include "catch_amalgamated.hpp"

#include <cstdint>

#include "../synthetic.hpp"
#include "../../normalize/denoise.hpp"
#include "../../normalize/orientation.hpp"

using aiaomr::purify::test::make_gray;
using aiaomr::purify::test::make_rgb;

TEST_CASE("orient: RGB 透传，灰度统一为 RGB", "[purify][normalize]") {
    const auto rgb = make_rgb(8, 6, 10, 20, 30);
    const auto oriented = aiaomr::purify::detail::orient(rgb);
    REQUIRE(oriented.ok());
    CHECK(oriented.value().width == 8);
    CHECK(oriented.value().height == 6);
    CHECK(oriented.value().channels == 3);
    CHECK(oriented.value().pixels == rgb.pixels);

    const auto gray = make_gray(5, 4, 77);
    const auto converted = aiaomr::purify::detail::orient(gray);
    REQUIRE(converted.ok());
    CHECK(converted.value().channels == 3);
    REQUIRE(converted.value().pixels.size() == 5u * 4u * 3u);
    for (const uint8_t value : converted.value().pixels) {
        CHECK(value == 77);
    }

    const aiaomr::common::Image empty;
    CHECK_FALSE(aiaomr::purify::detail::orient(empty).ok());
}

TEST_CASE("rotate_quarter: 90/180/270 无损且可逆", "[purify][normalize]") {
    auto image = make_rgb(5, 3);
    // 每个像素写入可区分值，旋转后逐像素可追溯。
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = static_cast<uint8_t>(x * 10 + 1);
            pixel[1] = static_cast<uint8_t>(y * 10 + 2);
            pixel[2] = 9;
        }
    }
    using aiaomr::purify::detail::QuarterTurn;
    const auto turn90 = aiaomr::purify::detail::rotate_quarter(image, QuarterTurn::k90);
    CHECK(turn90.width == 3);
    CHECK(turn90.height == 5);
    const auto back = aiaomr::purify::detail::rotate_quarter(turn90, QuarterTurn::k270);
    CHECK(back.width == image.width);
    CHECK(back.height == image.height);
    CHECK(back.pixels == image.pixels);

    const auto turn180 = aiaomr::purify::detail::rotate_quarter(image, QuarterTurn::k180);
    const auto back180 = aiaomr::purify::detail::rotate_quarter(turn180, QuarterTurn::k180);
    CHECK(back180.pixels == image.pixels);

    // 90 度顺时针：原 (0,0) 应落在新图右上角。
    CHECK(turn90.pixel(2, 0)[0] == image.pixel(0, 0)[0]);
}

TEST_CASE("median_denoise: 去掉孤立噪声、不动整片区域", "[purify][normalize]") {
    auto image = make_rgb(9, 9);
    uint8_t* center = image.pixel(4, 4);
    center[0] = 0;
    center[1] = 0;
    center[2] = 0;
    aiaomr::purify::detail::median_denoise(image);
    const uint8_t* after = image.pixel(4, 4);
    CHECK(after[0] == 255);
    CHECK(after[1] == 255);
    CHECK(after[2] == 255);

    auto small = make_rgb(1, 1, 12, 34, 56);
    aiaomr::purify::detail::median_denoise(small);
    CHECK(small.pixels.size() == 3u);
    CHECK(small.pixel(0, 0)[0] == 12);

    aiaomr::common::Image empty;
    aiaomr::purify::detail::median_denoise(empty);   // 不应崩
    CHECK(empty.empty());
}
