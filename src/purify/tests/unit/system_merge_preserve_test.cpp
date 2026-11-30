#include "catch_amalgamated.hpp"

#include <cmath>
#include <vector>

#include "aiaomr/purify/api.hpp"

#include "system_merge_fixture.hpp"

using namespace aiaomr::purify::test::system_merge;

// ordered_sequence preserve_input_pages：页边界/页序/页宽与 band 留白语义。
TEST_CASE("ordered_sequence preserve_input_pages: 每页来源 frame 唯一、页序=输入序、尺寸≤max_side",
          "[purify][system][page-boundary]") {
    const Image canvas = make_page_canvas();
    const Image upper = crop_rows(canvas, 0, 900);
    const Image lower = crop_rows(canvas, 400, 1000);
    const std::vector<Image> frames{upper, lower};

    const StitchOutput preserved = run_ordered_domain(frames, /*preserve_input_pages=*/true);
    REQUIRE_FALSE(preserved.pages.empty());
    int previous_source = -1;
    for (const aiaomr::purify::detail::StitchedPage& page : preserved.pages) {
        REQUIRE(page.sources.size() == 1); // 每页只含一个输入 frame
        const int source = page.sources.front();
        CHECK(source >= previous_source); // 页序=输入页序（同帧内允许多页）
        previous_source = source;
        CHECK(page.image.height <= effective_page_max_side(PurifyOptions{}));
        CHECK(page.image.width <= effective_page_max_side(PurifyOptions{}));
    }

    // 关闭开关：仍可能按 max_side 跨帧打包（旧视频滚动语料行为），页数更少。
    const StitchOutput packed = run_ordered_domain(frames, /*preserve_input_pages=*/false);
    REQUIRE_FALSE(packed.pages.empty());
    CHECK(packed.pages.size() < preserved.pages.size());
}

TEST_CASE("ordered_sequence preserve_input_pages: 单帧超高按 max_side 在帧内切页",
          "[purify][system][page-boundary]") {
    Image tall = blank_page(400, 1400);
    const int tops[] = {40, 310, 560, 830, 1110};
    for (int index = 0; index < 5; ++index) {
        paint_system(tall, tops[index], kStaffSpacing, kTabSpacing, index);
    }
    const std::vector<Image> frames{tall};
    const StitchOutput stitched = run_ordered_domain(frames, /*preserve_input_pages=*/true,
                                                     /*max_side_px=*/500);
    REQUIRE(stitched.pages.size() >= 2); // 单帧超高：帧内切页
    for (const aiaomr::purify::detail::StitchedPage& page : stitched.pages) {
        REQUIRE(page.sources.size() == 1);
        CHECK(page.sources.front() == 0); // 所有页仍来自同一输入帧
        CHECK(page.image.height <= 500);
        CHECK(page.image.width <= 500);
    }

    // 空输入/单帧边界：空输入不产页；单帧小图产 1 页。
    const std::vector<Image> empty;
    CHECK(run_ordered_domain(empty, true).pages.empty());
    const std::vector<Image> single{crop_rows(tall, 0, 500)};
    const StitchOutput one = run_ordered_domain(single, true);
    REQUIRE(one.pages.size() == 1);
    CHECK(one.pages.front().sources.size() == 1);
    CHECK(one.pages.front().sources.front() == 0);
}

TEST_CASE("ordered_sequence preserve: 不同宽输入页使用各自宽度且不超过 max_side",
          "[purify][system][page-boundary]") {
    Image wide = blank_page(420, 700);
    paint_system(wide, 60, kStaffSpacing, kTabSpacing, 1);
    paint_system(wide, 330, kStaffSpacing, kTabSpacing, 2);
    Image narrow = blank_page(360, 700);
    paint_system(narrow, 60, kStaffSpacing, kTabSpacing, 3);
    paint_system(narrow, 330, kStaffSpacing, kTabSpacing, 4);
    const std::vector<Image> frames{wide, narrow};
    const StitchOutput out = run_ordered_domain(frames, /*preserve_input_pages=*/true);
    REQUIRE(out.pages.size() >= 2);
    CHECK(out.pages.front().image.width == 420); // 不取全局 min(360)
    CHECK(out.pages.back().image.width == 360);
    for (const aiaomr::purify::detail::StitchedPage& page : out.pages) {
        CHECK(page.image.width <= effective_page_max_side(PurifyOptions{}));
        CHECK(page.image.height <= effective_page_max_side(PurifyOptions{}));
    }
}

TEST_CASE("band 留白语义：按源页高比例（记录 task-67 归一前的行为）",
          "[purify][system][page-boundary]") {
    // 页高比例 6%/5%，最小值 24/18；preserve_input_pages 下一页高≈输入图高，留白随输入页变化。
    CHECK(aiaomr::purify::detail::band_extra_top(1440) ==
          static_cast<int>(std::lround(1440 * 0.06)));
    CHECK(aiaomr::purify::detail::band_extra_bottom(1440) ==
          static_cast<int>(std::lround(1440 * 0.05)));
    CHECK(aiaomr::purify::detail::band_extra_top(200) == 24);
    CHECK(aiaomr::purify::detail::band_extra_bottom(200) == 18);
    CHECK(aiaomr::purify::detail::band_extra_top(1440) >
          aiaomr::purify::detail::band_extra_top(700));
}
