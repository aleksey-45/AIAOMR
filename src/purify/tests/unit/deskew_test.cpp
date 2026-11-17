#include "catch_amalgamated.hpp"

#include <cmath>

#include "../synthetic.hpp"
#include "../../deskew/estimate.hpp"
#include "../../deskew/rotate.hpp"

using aiaomr::purify::detail::estimate_skew_deg;
using aiaomr::purify::detail::rotate_to_level;
using namespace aiaomr::purify::test;
namespace common = aiaomr::common;

namespace {

common::Image make_staff_page(int width = 800, int height = 600) {
    auto image = make_rgb(width, height);
    draw_music(image, 60, 80, width - 120, height - 160, 10);
    return image;
}

}  // namespace

TEST_CASE("deskew: 水平页估计接近 0", "[purify][deskew]") {
    const auto page = make_staff_page();
    const auto angle = estimate_skew_deg(page, 5.0);
    REQUIRE(angle.ok());
    CHECK(std::fabs(angle.value()) <= 0.2);
}

TEST_CASE("deskew: 正/负 2 度倾斜能被估计并校正", "[purify][deskew]") {
    const auto page = make_staff_page();
    const auto tilted = rotate_copy(page, 2.0);
    const auto estimated = estimate_skew_deg(tilted, 5.0);
    REQUIRE(estimated.ok());
    // 合成方向与修正角约定一致：旋转 +2° 后应估出约 -2°。
    CHECK(std::fabs(estimated.value() + 2.0) <= 0.35);

    const auto corrected = rotate_to_level(tilted, estimated.value());
    REQUIRE(corrected.ok());
    const auto residual = estimate_skew_deg(corrected.value(), 5.0);
    REQUIRE(residual.ok());
    CHECK(std::fabs(residual.value()) <= 0.3);

    const auto tilted_negative = rotate_copy(page, -2.0);
    const auto estimated_negative = estimate_skew_deg(tilted_negative, 5.0);
    REQUIRE(estimated_negative.ok());
    CHECK(std::fabs(estimated_negative.value() - 2.0) <= 0.35);
}

TEST_CASE("deskew: 空白页返回 0 而不是乱转", "[purify][deskew]") {
    const auto blank = make_rgb(300, 200);
    const auto angle = estimate_skew_deg(blank, 5.0);
    REQUIRE(angle.ok());
    CHECK(angle.value() == 0.0);

    const common::Image empty;
    CHECK_FALSE(estimate_skew_deg(empty, 5.0).ok());
}

TEST_CASE("deskew: mask 随旋转最近邻同步", "[purify][deskew]") {
    auto mask = aiaomr::purify::detail::make_mask(400, 300);
    aiaomr::purify::detail::fill_mask_rect(mask, common::Rect{100, 100, 100, 50}, 255);
    const auto rotated_mask = aiaomr::purify::detail::rotate_mask_nearest(mask, 2.0);
    REQUIRE(rotated_mask.ok());
    const auto image = make_rgb(400, 300);
    const auto rotated_image = rotate_to_level(image, 2.0);
    REQUIRE(rotated_image.ok());
    CHECK(rotated_mask.value().width == rotated_image.value().width);
    CHECK(rotated_mask.value().height == rotated_image.value().height);
    std::size_t marked = 0;
    for (const uint8_t value : rotated_mask.value().bits) {
        marked += value != 0 ? 1 : 0;
    }
    // 最近邻重采样只轻微改变覆盖面积（±10%）。
    CHECK(marked > 4500);
    CHECK(marked < 5500);
}

TEST_CASE("deskew: 旋转白底扩边、零角度不改变像素", "[purify][deskew]") {
    const auto page = make_staff_page(400, 300);
    const auto same = rotate_to_level(page, 0.0);
    REQUIRE(same.ok());
    CHECK(same.value().width == page.width);
    CHECK(same.value().height == page.height);
    CHECK(same.value().pixels == page.pixels);

    const auto rotated = rotate_to_level(page, 2.0);
    REQUIRE(rotated.ok());
    CHECK(rotated.value().width >= page.width);
    CHECK(rotated.value().height >= page.height);
    // 空白角应为白底（不是黑）。
    CHECK(rotated.value().pixel(0, 0)[0] == 255);

    const common::Image empty;
    CHECK_FALSE(rotate_to_level(empty, 2.0).ok());
}
