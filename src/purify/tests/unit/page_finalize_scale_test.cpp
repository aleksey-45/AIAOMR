#include "catch_amalgamated.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "assertions.hpp"

#include "../../page_finalize.hpp"
#include "../../stitch/overlap.hpp"

namespace {

using aiaomr::common::Image;
using aiaomr::purify::Mask;
using aiaomr::purify::PurifiedSet;
using aiaomr::purify::PurifyOptions;
using aiaomr::purify::PurifyWarning;
using aiaomr::purify::detail::append_stitched_pages;
using aiaomr::purify::detail::StitchedPage;

// 白底 + 全宽横线（模拟谱线）：thickness 行墨、间隔 spacing 行。
Image staff_lines_page(int width, int height, int spacing, int thickness) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    for (int y = spacing; y + thickness < height; y += spacing) {
        for (int row = y; row < y + thickness; ++row) {
            for (int x = 0; x < width; ++x) {
                uint8_t* pixel = image.pixel(x, row);
                pixel[0] = 30;
                pixel[1] = 30;
                pixel[2] = 30;
            }
        }
    }
    return image;
}

PurifyOptions options_for(int max_side, bool evaluation_mode = false) {
    PurifyOptions options;
    options.enable_deskew = false;
    options.enable_denoise = false;
    options.page_max_side_px = max_side;
    options.keep_page_mask = false;
    options.evaluation_mode = evaluation_mode;
    return options;
}

} // namespace

TEST_CASE("页面收口：超 max_side 先按 seams 切页，不缩放", "[purify][finalize]") {
    PurifiedSet set;
    StitchedPage stitched_page;
    stitched_page.image = staff_lines_page(200, 1000, 10, 1);
    stitched_page.seams = {500};
    std::vector<StitchedPage> pages{std::move(stitched_page)};
    aiaomr::purify::detail::StitchOutput stitched;
    stitched.pages = std::move(pages);
    const std::array<int, 1> source_map{0};
    append_stitched_pages(stitched, source_map, "frame_", options_for(600), set);

    REQUIRE(set.pages.size() == 2);
    // 切页后每页再按内容框裁白边：高度只会变小，不能超过一页的 500。
    CHECK(set.pages[0].image.height < 500);
    CHECK(set.pages[0].image.height > 0);
    CHECK(set.pages[1].image.height < 500);
    CHECK(set.pages[1].image.height > 0);
    CHECK(aiaomr::test_support::has_warning_code(set.report.warnings, "page_split"));
    CHECK_FALSE(aiaomr::test_support::has_warning_code(set.report.warnings, "page_scaled"));
    CHECK_FALSE(set.report.degraded);
}

TEST_CASE("页面收口：无法切页时缩放并给 page_scaled/尺度守卫", "[purify][finalize]") {
    PurifiedSet set;
    StitchedPage stitched_page;
    stitched_page.image = staff_lines_page(200, 1000, 10, 1);
    // 无 seam：只能整页缩放；10px 线距 * 0.6 = 6px < 最小 8px、1px 线厚 * 0.6 < 1px。
    aiaomr::purify::detail::StitchOutput stitched;
    stitched.pages.push_back(std::move(stitched_page));
    const std::array<int, 1> source_map{0};
    append_stitched_pages(stitched, source_map, "frame_", options_for(600), set);

    REQUIRE(set.pages.size() == 1);
    CHECK(set.pages[0].image.height <= 600);
    REQUIRE(aiaomr::test_support::has_warning_code(set.report.warnings, "page_scaled"));
    CHECK(aiaomr::test_support::has_warning_code(set.report.warnings, "page_scale_degraded"));
    CHECK(set.report.degraded);
    bool has_metrics = false;
    for (const PurifyWarning& warning : set.report.warnings) {
        if (warning.code == "page_scaled" &&
            warning.message.find("line_thickness=") != std::string::npos &&
            warning.message.find("staff_spacing=") != std::string::npos) {
            has_metrics = true;
        }
    }
    CHECK(has_metrics);
}

TEST_CASE("页面收口：评估模式 UI 覆盖过高标 degraded", "[purify][finalize]") {
    PurifiedSet set;
    set.report.warnings.push_back({"mask_high_coverage", "ui mask covers 0.55", std::nullopt});
    StitchedPage stitched_page;
    stitched_page.image = staff_lines_page(200, 300, 10, 1);
    aiaomr::purify::detail::StitchOutput stitched;
    stitched.pages.push_back(std::move(stitched_page));
    const std::array<int, 1> source_map{0};
    append_stitched_pages(stitched, source_map, "frame_", options_for(4096, true), set);

    CHECK(set.report.degraded);
    CHECK(aiaomr::test_support::has_warning_code(set.report.warnings, "ui_cover_degraded"));
}

TEST_CASE("页面收口：source_map 映射输入帧并按首次出现去重", "[purify][finalize]") {
    PurifiedSet set;
    StitchedPage stitched_page;
    stitched_page.image = staff_lines_page(200, 120, 10, 1);
    // 三个段来自输入帧 4/2/4（S 一帧切多段）；source_frames 应是输入帧号且不重复。
    stitched_page.sources = {0, 1, 2};
    aiaomr::purify::detail::StitchOutput stitched;
    stitched.pages.push_back(std::move(stitched_page));
    const std::array<int, 3> source_map{4, 2, 4};
    PurifyOptions options = options_for(4096);
    options.source_ids = {"f0.png", "f1.png", "f2.png", "f3.png", "f4.png"};
    append_stitched_pages(stitched, source_map, "frame_", options, set);

    REQUIRE(set.pages.size() == 1);
    CHECK(set.pages[0].source_frames == std::vector<int>{4, 2});
    CHECK(set.pages[0].source_id == "f4.png+f2.png");
}

TEST_CASE("页面收口：评估模式关闭时 UI 覆盖只保留原 warning", "[purify][finalize]") {
    PurifiedSet set;
    set.report.warnings.push_back({"mask_high_coverage", "ui mask covers 0.55", std::nullopt});
    StitchedPage stitched_page;
    stitched_page.image = staff_lines_page(200, 300, 10, 1);
    aiaomr::purify::detail::StitchOutput stitched;
    stitched.pages.push_back(std::move(stitched_page));
    const std::array<int, 1> source_map{0};
    append_stitched_pages(stitched, source_map, "frame_", options_for(4096, false), set);

    CHECK_FALSE(set.report.degraded);
    CHECK_FALSE(aiaomr::test_support::has_warning_code(set.report.warnings, "ui_cover_degraded"));
}
