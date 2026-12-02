#include "catch_amalgamated.hpp"

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

#include "../../page_finalize.hpp"

namespace common = aiaomr::common;

namespace {

using aiaomr::common::Image;
using aiaomr::purify::PurifiedPage;
using aiaomr::purify::PurifyWarning;
using aiaomr::purify::ScoreSystem;
using aiaomr::purify::detail::crop_page_to_content;

// 白底 + 深灰墨块：墨块 (40,30)-(120,90)，用于确定裁切边界（纯黑白会让 Otsu 返回 0）。
Image ink_block_page(int width, int height) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    for (int y = 30; y < 90; ++y) {
        for (int x = 40; x < 120; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = 40;
            pixel[1] = 40;
            pixel[2] = 40;
        }
    }
    return image;
}

Image blank_page(int width, int height) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    return image;
}

} // namespace

TEST_CASE("页收口：按内容框直接裁白边并同步坐标", "[purify][trim]") {
    PurifiedPage page;
    page.image = ink_block_page(200, 160);
    page.seams = {40, 150}; // 40 在内容框内、150 裁后越界丢弃
    page.system_origins.push_back({{50, 60, 140, 40}, {}, 1.0});
    ScoreSystem system;
    system.band = common::Rect{50, 60, 140, 40};
    system.core = common::Rect{60, 70, 120, 20};
    system.rows.push_back({common::RowKind::kStaff, {72.0f, 80.0f}});
    system.merged_from.push_back({0, 10, 20}); // 原始帧行号，不应平移
    page.systems.push_back(system);

    std::vector<PurifyWarning> warnings;
    crop_page_to_content(page, 0.01, warnings);

    // 外扩 ceil(0.01×200)=2 → 内容框 (38,28)-(122,92)：84×64。
    REQUIRE(page.image.width == 84);
    REQUIRE(page.image.height == 64);
    CHECK(warnings.empty());

    REQUIRE(page.seams.size() == 1);
    CHECK(page.seams[0] == 12); // 40 - 28

    REQUIRE(page.systems.size() == 1);
    const ScoreSystem& shifted = page.systems.front();
    CHECK(shifted.band.x == 12); // 50 - 38
    CHECK(shifted.band.y == 32); // 60 - 28
    CHECK(shifted.band.height == 40);
    CHECK(shifted.core.x == 22); // 60 - 38
    CHECK(shifted.core.y == 42); // 70 - 28
    REQUIRE(shifted.rows.size() == 1);
    REQUIRE(shifted.rows[0].lines.size() == 2);
    CHECK(shifted.rows[0].lines[0] == Catch::Approx(44.0f)); // 72 - 28
    CHECK(shifted.rows[0].lines[1] == Catch::Approx(52.0f)); // 80 - 28
    REQUIRE(shifted.merged_from.size() == 1);
    CHECK(shifted.merged_from[0].y0 == 10);
    CHECK(shifted.merged_from[0].y1 == 20);

    REQUIRE(page.system_origins.size() == 1);
    CHECK(page.system_origins.front().band.x == 12);
    CHECK(page.system_origins.front().band.y == 32);
}

TEST_CASE("页收口：找不到内容框时保持整页并 warning", "[purify][trim]") {
    PurifiedPage page;
    page.image = blank_page(64, 48);
    std::vector<PurifyWarning> warnings;
    crop_page_to_content(page, 0.01, warnings);

    CHECK(page.image.width == 64);
    CHECK(page.image.height == 48);
    REQUIRE(warnings.size() == 1);
    CHECK(warnings.front().code == "content_not_found");
}