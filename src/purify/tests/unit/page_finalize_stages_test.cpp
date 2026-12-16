#include "catch_amalgamated.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "assertions.hpp"

#include "../../page_finalize.hpp"
#include "../../page_finalize_internal.hpp"

namespace {

using aiaomr::common::Image;
using aiaomr::purify::Mask;
using aiaomr::purify::PurifiedPage;
using aiaomr::purify::PurifiedSet;
using aiaomr::purify::PurifyOptions;
using aiaomr::purify::PurifyWarning;
using aiaomr::purify::SystemOrigin;
using aiaomr::purify::detail::add_page_scale_warnings;
using aiaomr::purify::detail::append_stitched_pages;
using aiaomr::purify::detail::collect_unique_source_indices;
using aiaomr::purify::detail::estimate_line_metrics;
using aiaomr::purify::detail::finalize_page;
using aiaomr::purify::detail::LineMetrics;
using aiaomr::purify::detail::split_by_seams;
using aiaomr::purify::detail::SplitPart;
using aiaomr::purify::detail::StitchedPage;
using aiaomr::purify::detail::StitchOutput;

bool has_warning(const std::vector<PurifyWarning>& warnings, const std::string& code) {
    return aiaomr::test_support::has_warning_code(warnings, code);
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

// 白底 + 全宽横线（模拟谱线）：thickness 行墨、间隔 spacing 行。
Image staff_lines_page(int width, int height, int spacing, int thickness) {
    Image image = blank_page(width, height);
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

Mask full_mask(int width, int height) {
    Mask mask;
    mask.width = width;
    mask.height = height;
    mask.bits.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return mask;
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

TEST_CASE("页面收口：seam 切页跳过 band 内接缝并裁剪 origins", "[purify][finalize][split]") {
    StitchedPage page;
    page.image = blank_page(200, 1000);
    page.mask = full_mask(200, 1000);
    // 未排序 + 重复 + 落在 band(460..540) 内的 500：只采用 gap 上的 400 与 700。
    page.seams = {700, 400, 500, 400, 300};
    page.system_origins.push_back({{0, 460, 200, 80}, {}, 1.0});

    const std::vector<SplitPart> parts = split_by_seams(page, 420);
    REQUIRE(parts.size() == 3);
    CHECK(parts[0].y0 == 0);
    CHECK(parts[0].y1 == 400);
    CHECK(parts[1].y0 == 400);
    CHECK(parts[1].y1 == 700);
    CHECK(parts[2].y0 == 700);
    CHECK(parts[2].y1 == 1000);
    CHECK(parts[0].image.width == 200);
    CHECK(parts[0].image.height == 400);
    CHECK(parts[1].image.height == 300);
    CHECK(parts[2].image.height == 300);
    REQUIRE(parts[0].mask.width == 200);
    CHECK(parts[0].mask.height == 400);
    CHECK(parts[1].mask.height == 300);
    CHECK(parts[0].seams == std::vector<int>{300});
    CHECK(parts[1].seams == std::vector<int>{100});
    CHECK(parts[2].seams.empty());
    CHECK(parts[0].origins.empty());
    REQUIRE(parts[1].origins.size() == 1);
    CHECK(parts[1].origins[0].band.x == 0);
    CHECK(parts[1].origins[0].band.y == 60);
    CHECK(parts[1].origins[0].band.width == 200);
    CHECK(parts[1].origins[0].band.height == 80);
    CHECK(parts[2].origins.empty());
}

TEST_CASE("页面收口：seam 落在 band 内无法切页时回退整页缩放", "[purify][finalize][split]") {
    StitchedPage page;
    page.image = blank_page(200, 1000);
    page.seams = {500};
    page.system_origins.push_back({{0, 450, 200, 100}, {}, 1.0});

    const std::vector<SplitPart> parts = split_by_seams(page, 600);
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].y0 == 0);
    CHECK(parts[0].y1 == 1000);
    CHECK(parts[0].seams == std::vector<int>{500});
    REQUIRE(parts[0].origins.size() == 1);
    CHECK(parts[0].origins[0].band.y == 450);

    PurifiedSet set;
    StitchOutput stitched;
    stitched.pages.push_back(std::move(page));
    const std::array<int, 1> source_map{0};
    append_stitched_pages(stitched, source_map, "frame_", options_for(600), set);

    REQUIRE(set.pages.size() == 1);
    CHECK(set.pages[0].image.width == 120);
    CHECK(set.pages[0].image.height == 600);
    CHECK(set.pages[0].seams == std::vector<int>{300});
    REQUIRE(set.pages[0].system_origins.size() == 1);
    CHECK(set.pages[0].system_origins[0].band.y == 270);
    CHECK(set.pages[0].system_origins[0].band.height == 60);
    CHECK(has_warning(set.report.warnings, "page_scaled"));
    CHECK_FALSE(has_warning(set.report.warnings, "page_split"));
    CHECK_FALSE(set.report.degraded);
}

TEST_CASE("页面收口：finalize_page 缩放同步 seams/origins 并夹取去重",
          "[purify][finalize][split]") {
    const Image image = blank_page(200, 1000);
    std::vector<SystemOrigin> origins;
    origins.push_back({{10, 100, 50, 400}, {}, 1.0});
    std::vector<PurifyWarning> warnings;
    const PurifiedPage page = finalize_page(image, Mask{}, {900, 100, 500, 590, 590, 594, 1000},
                                            origins, "page_001", options_for(600), warnings);

    REQUIRE(page.image.width == 120);
    REQUIRE(page.image.height == 600);
    // 0.6 缩放后排序/去重；越界 seam 夹到 height-1。
    CHECK(page.seams == std::vector<int>{60, 300, 354, 356, 540, 599});
    REQUIRE(page.system_origins.size() == 1);
    CHECK(page.system_origins[0].band.x == 6);
    CHECK(page.system_origins[0].band.y == 60);
    CHECK(page.system_origins[0].band.width == 30);
    CHECK(page.system_origins[0].band.height == 240);
    CHECK(page.source_id == "page_001");
    CHECK(has_warning(warnings, "page_scaled"));
    CHECK_FALSE(has_warning(warnings, "page_scale_degraded"));
    CHECK_FALSE(has_warning(warnings, "page_split"));
}

TEST_CASE("页面收口：按 seam 切页命名与 max_pages 截断", "[purify][finalize][split]") {
    PurifiedSet set;
    StitchedPage page;
    page.image = blank_page(200, 1000);
    page.seams = {400, 700};
    page.sources = {0};
    StitchOutput stitched;
    stitched.pages.push_back(std::move(page));
    const std::array<int, 1> source_map{0};
    PurifyOptions options = options_for(420);
    options.max_pages = 2;
    append_stitched_pages(stitched, source_map, "frame_", options, set);

    REQUIRE(set.pages.size() == 2);
    CHECK(set.pages[0].source_id == "frame_000-part1");
    CHECK(set.pages[1].source_id == "frame_000-part2");
    CHECK(set.pages[0].index == 0);
    CHECK(set.pages[1].index == 1);
    CHECK(has_warning(set.report.warnings, "page_split"));
    CHECK(has_warning(set.report.warnings, "max_pages_exceeded"));
}

TEST_CASE("页面收口：source_map 越界/重复按首次出现去重", "[purify][finalize][split]") {
    StitchedPage page;
    page.sources = {-1, 5, 0, 2, 2, 1};
    const std::array<int, 3> source_map{7, 8, 9};
    const std::vector<int> indices = collect_unique_source_indices(page, source_map);
    CHECK(indices == std::vector<int>{7, 9, 8});
}

TEST_CASE("页面收口：线厚/线距度量用于缩放退化判定", "[purify][finalize][split][metrics]") {
    const Image lines = staff_lines_page(200, 400, 10, 2);
    const LineMetrics metrics = estimate_line_metrics(lines);
    REQUIRE(metrics.valid());
    CHECK(metrics.thickness_px == Catch::Approx(2.0));
    CHECK(metrics.spacing_px == Catch::Approx(10.0));
    CHECK_FALSE(estimate_line_metrics(blank_page(64, 48)).valid());

    // 缩放 0.6 后线距 6px < 8px、线厚 1.2px >= 1px：只触线距下限，必须标 degraded。
    std::vector<PurifyWarning> degraded_warnings;
    add_page_scale_warnings(degraded_warnings, 200, 400, 120, 240, 0.6, metrics);
    CHECK(has_warning(degraded_warnings, "page_scaled"));
    CHECK(has_warning(degraded_warnings, "page_scale_degraded"));

    // 无线可测时不编造尺度，只在 page_scaled 里明确 line_metrics=unavailable。
    std::vector<PurifyWarning> unavailable_warnings;
    add_page_scale_warnings(unavailable_warnings, 64, 48, 32, 24, 0.5, LineMetrics{});
    REQUIRE(unavailable_warnings.size() == 1);
    CHECK(has_warning(unavailable_warnings, "page_scaled"));
    CHECK(unavailable_warnings.front().message.find("line_metrics=unavailable") !=
          std::string::npos);
    CHECK_FALSE(has_warning(unavailable_warnings, "page_scale_degraded"));
}
