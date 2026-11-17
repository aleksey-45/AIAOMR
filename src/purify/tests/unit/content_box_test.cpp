#include "catch_amalgamated.hpp"

#include <vector>

#include "../synthetic.hpp"
#include "../../crop/content_box.hpp"

using aiaomr::purify::detail::find_content_box;
using namespace aiaomr::purify::test;
namespace common = aiaomr::common;

namespace {

void draw_black_border(common::Image& image, int thickness) {
    fill_rect(image, common::Rect{0, 0, image.width, thickness}, 0, 0, 0);
    fill_rect(image, common::Rect{0, image.height - thickness, image.width, thickness}, 0, 0, 0);
    fill_rect(image, common::Rect{0, 0, thickness, image.height}, 0, 0, 0);
    fill_rect(image, common::Rect{image.width - thickness, 0, thickness, image.height}, 0, 0, 0);
}

}  // namespace

TEST_CASE("content_box: 黑边被排除，内容框贴住乐谱区", "[purify][crop]") {
    auto image = make_rgb(480, 360);
    draw_black_border(image, 20);
    const common::Rect music = draw_music(image, 80, 70, 320, 220);
    const auto box = find_content_box(image, 0.0);
    INFO("find_content_box error: " << box.error().message);
    REQUIRE(box.ok());
    // 黑边（20px）与白 gap 都要排除；留 8px 容差给缩略图投影。
    CHECK(box.value().x >= 70);
    CHECK(box.value().y >= 60);
    CHECK(box.value().x1() <= music.x1() + 2);
    CHECK(box.value().y1() <= music.y1() + 2);
    CHECK(box.value().x < music.x1());
    CHECK(box.value().y < music.y1());
}

TEST_CASE("content_box: 纯白边被排除", "[purify][crop]") {
    auto image = make_rgb(400, 300);
    const common::Rect music = draw_music(image, 90, 80, 240, 160);
    const auto box = find_content_box(image, 0.0);
    REQUIRE(box.ok());
    CHECK(box.value().x >= music.x - 6);
    CHECK(box.value().y >= music.y - 6);
    CHECK(box.value().x1() <= music.x1() + 6);
    CHECK(box.value().y1() <= music.y1() + 6);
}

TEST_CASE("content_box: 装订阴影列被排除", "[purify][crop]") {
    auto image = make_rgb(500, 360);
    // 左侧 50px 渐变阴影（从深到浅），模拟扫描装订。
    for (int x = 0; x < 50; ++x) {
        const uint8_t value = static_cast<uint8_t>(40 + x * 4);
        fill_rect(image, common::Rect{x, 0, 1, image.height}, value, value, value);
    }
    const common::Rect music = draw_music(image, 120, 70, 300, 200);
    const auto box = find_content_box(image, 0.0);
    REQUIRE(box.ok());
    CHECK(box.value().x >= music.x - 10);
    CHECK(box.value().x < music.x1());
    CHECK(box.value().y >= music.y - 10);
}

TEST_CASE("content_box: 外扩 margin 生效且不越界", "[purify][crop]") {
    auto image = make_rgb(400, 300);
    draw_music(image, 60, 50, 280, 200);
    const auto bare = find_content_box(image, 0.0);
    const auto expanded = find_content_box(image, 0.05);
    REQUIRE(bare.ok());
    REQUIRE(expanded.ok());
    CHECK(expanded.value().x <= bare.value().x);
    CHECK(expanded.value().y <= bare.value().y);
    CHECK(expanded.value().x1() >= bare.value().x1());
    CHECK(expanded.value().y1() >= bare.value().y1());
    CHECK(expanded.value().x >= 0);
    CHECK(expanded.value().y >= 0);
    CHECK(expanded.value().x1() <= image.width);
    CHECK(expanded.value().y1() <= image.height);

    // 全幅内容 + 大 margin：结果夹在页内。
    auto full = make_rgb(200, 100);
    draw_music(full, 0, 0, 200, 100);
    const auto clipped = find_content_box(full, 0.2);
    REQUIRE(clipped.ok());
    CHECK(clipped.value().x == 0);
    CHECK(clipped.value().y == 0);
    CHECK(clipped.value().x1() == 200);
    CHECK(clipped.value().y1() == 100);
}

TEST_CASE("content_box: 空白/纯色/坏图返回错误", "[purify][crop]") {
    const auto blank = make_rgb(120, 80);
    const auto blank_box = find_content_box(blank, 0.01);
    REQUIRE_FALSE(blank_box.ok());
    CHECK(blank_box.error().code == common::ErrorCode::kPurifyFailed);

    const auto dark = make_rgb(60, 40, 0, 0, 0);
    const auto dark_box = find_content_box(dark, 0.01);
    REQUIRE_FALSE(dark_box.ok());
    CHECK(dark_box.error().code == common::ErrorCode::kPurifyFailed);

    const common::Image empty;
    const auto empty_box = find_content_box(empty, 0.01);
    REQUIRE_FALSE(empty_box.ok());
    CHECK(empty_box.error().code == common::ErrorCode::kImageInvalid);

    auto broken = make_rgb(10, 10);
    broken.pixels.resize(7);
    const auto broken_box = find_content_box(broken, 0.01);
    REQUIRE_FALSE(broken_box.ok());
    CHECK(broken_box.error().code == common::ErrorCode::kImageInvalid);
}
