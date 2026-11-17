#include "catch_amalgamated.hpp"

#include <cmath>

#include "../synthetic.hpp"
#include "../../crop/scroll_region.hpp"
#include "../../mask/ui.hpp"

using aiaomr::purify::detail::detect_ui_mask;
using aiaomr::purify::detail::scroll_content_rect;
using namespace aiaomr::purify::test;
namespace common = aiaomr::common;

TEST_CASE("ui_mask: 干净乐谱页不误标", "[purify][mask]") {
    auto image = make_rgb(400, 300);
    draw_music(image, 40, 80, 320, 140);
    const auto result = detect_ui_mask(image);
    CHECK(result.coverage == 0.0);
    REQUIRE(result.mask.width == image.width);
    REQUIRE(result.mask.height == image.height);
    CHECK(result.mask.bits.size() == static_cast<std::size_t>(image.width) * image.height);
}

TEST_CASE("ui_mask: 顶部黑色 UI 条被标为无证据且不误伤乐谱", "[purify][mask]") {
    auto image = make_rgb(400, 300);
    fill_rect(image, common::Rect{0, 0, 400, 30}, 0, 0, 0);
    draw_music(image, 40, 90, 320, 140);
    const auto result = detect_ui_mask(image);
    CHECK(result.coverage > 0.05);
    CHECK(result.coverage < 0.2);
    CHECK(result.mask.at(200, 10) == 255);
    CHECK(result.mask.at(200, 150) == 0);
    CHECK(result.mask.at(50, 200) == 0);
}

TEST_CASE("ui_mask: 右侧滚动条与底部播放器区域被标记", "[purify][mask]") {
    auto image = make_rgb(400, 300);
    fill_rect(image, common::Rect{0, 270, 400, 30}, 40, 40, 40);     // 播放器
    fill_rect(image, common::Rect{392, 0, 8, 300}, 180, 180, 180);   // 滚动条（画在播放器之上）
    draw_music(image, 30, 80, 320, 150);
    const auto result = detect_ui_mask(image);
    CHECK(result.mask.at(396, 150) == 255);
    CHECK(result.mask.at(200, 285) == 255);
    CHECK(result.mask.at(200, 150) == 0);
    CHECK(result.coverage > 0.0);

    const common::Rect content = scroll_content_rect(image, result.mask);
    CHECK(content.y == 0);
    CHECK(content.y1() <= 270);
    CHECK(content.x1() <= 392);
    CHECK(content.x < content.x1());
}

TEST_CASE("ui_mask: 坏图返回空掩码而不是崩溃", "[purify][mask]") {
    const common::Image empty;
    const auto result = detect_ui_mask(empty);
    CHECK(result.mask.empty());
    CHECK(result.coverage == 0.0);

    auto broken = make_rgb(20, 20);
    broken.pixels.resize(3);
    const auto broken_result = detect_ui_mask(broken);
    CHECK(broken_result.mask.empty());
}
