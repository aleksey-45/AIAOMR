#include "catch_amalgamated.hpp"

#include <vector>

#include "aiaomr/purify/api.hpp"

#include "system_merge_fixture.hpp"

using namespace aiaomr::purify::test::system_merge;

// cut plan：诊断期望页边界、接线回归、preserve 页序单调。
TEST_CASE("cut plan Phase A: plan 期望页边界/来源与实际上报一致（仅诊断）",
          "[purify][system][cut-plan]") {
    const Image canvas = make_page_canvas();
    const Image upper = crop_rows(canvas, 0, 900);
    const Image lower = crop_rows(canvas, 400, 1000);
    const Image third = crop_rows(canvas, 800, 600);
    const std::vector<Image> two{upper, lower};
    const std::vector<Image> three{upper, lower, third};
    const std::vector<Image> single{upper};

    const StitchOutput ordered_legacy = run_stitch(two); // preserve=false（legacy）
    CHECK(count_warnings(ordered_legacy, "cut_plan_mismatch") == 0);
    const StitchOutput ordered_preserve = run_ordered_domain(two, /*preserve_input_pages=*/true);
    CHECK(count_warnings(ordered_preserve, "cut_plan_mismatch") == 0);
    const StitchOutput three_preserve = run_ordered_domain(three, /*preserve_input_pages=*/true);
    CHECK(count_warnings(three_preserve, "cut_plan_mismatch") == 0);
    const StitchOutput three_legacy = run_ordered_domain(three, /*preserve_input_pages=*/false);
    CHECK(count_warnings(three_legacy, "cut_plan_mismatch") == 0);
    const StitchOutput single_out = run_ordered_domain(single, /*preserve_input_pages=*/true);
    CHECK(count_warnings(single_out, "cut_plan_mismatch") == 0);
}

TEST_CASE("cut-plan 接线回归：不同宽输入帧不越界，页宽=该页输入帧宽",
          "[purify][system][cut-plan]") {
    Image wide = blank_page(420, 700);
    paint_system(wide, 60, kStaffSpacing, kTabSpacing, 1);
    paint_system(wide, 330, kStaffSpacing, kTabSpacing, 2);
    Image narrow = blank_page(360, 700);
    paint_system(narrow, 60, kStaffSpacing, kTabSpacing, 3);
    paint_system(narrow, 330, kStaffSpacing, kTabSpacing, 4);
    const std::vector<Image> frames{wide, narrow};
    const PurifyOptions defaults;
    const StitchOutput preserved = run_ordered_domain(frames, /*preserve_input_pages=*/true);
    REQUIRE_FALSE(preserved.pages.empty());
    for (const auto& page : preserved.pages) {
        REQUIRE(page.sources.size() == 1); // 一输入图一页
        CHECK(page.cut_preserve_input_pages);
        CHECK(page.cut_first_band >= 0);
        CHECK(page.cut_last_band >= page.cut_first_band);
        CHECK(page.image.width <= effective_page_max_side(defaults));
        CHECK(page.image.height <= effective_page_max_side(defaults));
    }
    CHECK(preserved.pages.front().image.width == 420);
    CHECK(preserved.pages.back().image.width == 360);
    CHECK(preserved.pages.front().cut_page_index == 0);

    // legacy：可跨帧打包，页序仍按输入序（不崩、尺寸不超 max）。
    const StitchOutput legacy = run_ordered_domain(frames, /*preserve_input_pages=*/false);
    REQUIRE_FALSE(legacy.pages.empty());
    for (const auto& page : legacy.pages) {
        CHECK_FALSE(page.cut_preserve_input_pages);
        CHECK(page.image.width <= effective_page_max_side(defaults));
        CHECK(page.image.height <= effective_page_max_side(defaults));
    }
}

TEST_CASE("preserve 页序单调（多帧重叠/merge 回归）：page_sources 不穿插",
          "[purify][system][cut-plan]") {
    const Image canvas = make_page_canvas();
    const std::vector<Image> frames{crop_rows(canvas, 0, 900), crop_rows(canvas, 350, 900),
                                    crop_rows(canvas, 700, 700), crop_rows(canvas, 300, 800)};
    const StitchOutput out = run_ordered_domain(frames, /*preserve_input_pages=*/true);
    REQUIRE_FALSE(out.pages.empty());
    int previous_source = -1;
    for (const auto& page : out.pages) {
        REQUIRE(page.sources.size() == 1); // 每页只含一个输入 frame
        CHECK(page.cut_preserve_input_pages);
        CHECK(page.sources.front() >= previous_source); // 页序=输入帧序（同帧可多页）
        previous_source = page.sources.front();
    }
}
