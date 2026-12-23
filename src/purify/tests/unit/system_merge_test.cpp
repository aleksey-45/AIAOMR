#include "catch_amalgamated.hpp"

#include <vector>

#include "aiaomr/common/api.hpp"

#include "system_merge_fixture.hpp"

using namespace aiaomr::purify::test::system_merge;

// 跨帧合并：帧缝切半系统、完整重复帧去重、无关帧判 merge_uncertain。
TEST_CASE("system merge: 帧缝切在同一条系统中间时合并并保留号行", "[purify][system][merge]") {
    const Image canvas = make_page_canvas();
    // 上帧到第 3 条系统的 staff 前两线就结束；下帧从第 3 条系统的号行底部开始。
    const Image upper = crop_rows(canvas, 0, 580);
    const Image lower = crop_rows(canvas, 545, 720);
    std::vector<Image> frames{upper, lower};

    // 前置条件：上帧丢掉帧底半系统（只剩 2 个带），下帧帧底那条只剩 3 根 TAB 弦的残行
    // 也被裁掉；下帧首带贴帧顶、行结构完整但号行被切。
    const auto upper_bands = extract_bands(upper);
    const auto lower_bands = extract_bands(lower);
    REQUIRE(upper_bands.ok);
    REQUIRE(lower_bands.ok);
    REQUIRE(upper_bands.bands.size() == 2);
    REQUIRE(lower_bands.bands.size() == 2);
    CHECK(overlap_band_count(upper_bands, lower_bands) == 0);
    CHECK(lower_bands.bands.front().y0 <= 6);

    const StitchOutput out = run_stitch(frames);
    REQUIRE(out.pages.size() == 1);
    CHECK(count_warnings(out, "system_merged_across_frames") == 1);
    CHECK(count_warnings(out, "system_merge_uncertain") == 0);
    const aiaomr::purify::detail::StitchedPage& page = out.pages.front();
    REQUIRE(page.system_origins.size() == 1);
    const aiaomr::purify::SystemOrigin& origin = page.system_origins.front();
    // 契约 §5.1：两条 merged_from；merged_from 非空时 confidence < 1.0。
    REQUIRE(origin.merged_from.size() == 2);
    CHECK(origin.merged_from[0].frame == 0);
    CHECK(origin.merged_from[1].frame == 1);
    CHECK(origin.merged_from[0].y1 > origin.merged_from[0].y0);
    CHECK(origin.merged_from[1].y1 > origin.merged_from[1].y0);
    CHECK(origin.merge_confidence > 0.0);
    CHECK(origin.merge_confidence <= 1.0);
    CHECK(origin.merge_confidence < 1.0);

    // 合并后 band 是页坐标矩形，包含“号行 + 完整 staff 五线 + TAB 四弦”。
    CHECK(origin.band.y >= 0);
    CHECK(origin.band.y1() <= page.image.height);
    CHECK(origin.band.height > 200);
    const Image band_image = aiaomr::common::crop_region(page.image, origin.band);
    const auto detected = detect_system_bands_by_spacing(to_gray(band_image));
    REQUIRE(detected.size() == 1);
    CHECK(detected[0].staff_lines == kStaffLines);
    CHECK(detected[0].tab_lines == kTabLines);

    // 号行像素保留：上帧缺失带（号行）原样出现在合并带顶部。
    const int strip_height = origin.merged_from[0].y1 - origin.merged_from[0].y0;
    const int expected_ink =
        dark_pixels(canvas, origin.merged_from[0].y0, origin.merged_from[0].y1);
    const int merged_ink = dark_pixels(page.image, origin.band.y, origin.band.y + strip_height);
    CHECK(expected_ink > 0);
    CHECK(merged_ink == expected_ink);

    // 合并只补内容不丢系统：上帧 2 条 + 合并后 1 条 + 下帧余下 1 条 = 4 条。
    CHECK(page_bands(page.image).size() == 4);
}

TEST_CASE("system merge: 完整重复帧走去重，不合并、记 duplicate_dropped",
          "[purify][system][merge]") {
    const Image canvas = make_page_canvas();
    // 上帧在第 2 条系统 TAB 前被截断（staff 5 线、TAB 0 弦）：残行在 extract_bands 阶段就被
    // 裁掉，只剩第 1 条完整行；下帧是两条完整副本。
    const Image upper = crop_rows(canvas, 0, 400);
    const Image lower = crop_rows(canvas, 0, 600);
    std::vector<Image> frames{upper, lower};
    const auto upper_bands = extract_bands(upper);
    const auto lower_bands = extract_bands(lower);
    REQUIRE(upper_bands.ok);
    REQUIRE(lower_bands.ok);
    REQUIRE(upper_bands.bands.size() == 1);
    REQUIRE(lower_bands.bands.size() == 2);
    REQUIRE(overlap_band_count(upper_bands, lower_bands) == 1);

    const StitchOutput out = run_stitch(frames);
    REQUIRE(out.pages.size() == 1);
    CHECK(count_warnings(out, "system_duplicate_dropped") == 1);
    CHECK(count_warnings(out, "system_merged_across_frames") == 0);
    CHECK(count_warnings(out, "system_merge_uncertain") == 0);
    const aiaomr::purify::detail::StitchedPage& page = out.pages.front();
    CHECK(page.system_origins.empty());
    // 更完整的一条（下帧的完整 TAB 版本）被保留：页里 2 条系统且都含完整 TAB。
    const auto bands = page_bands(page.image);
    REQUIRE(bands.size() == 2);
    CHECK(bands[1].staff_lines == kStaffLines);
    CHECK(bands[1].tab_lines == kTabLines);
}

TEST_CASE("system merge: 无关帧不合并、内容不丢、记 merge_uncertain", "[purify][system][merge]") {
    const Image canvas = make_page_canvas();
    const Image upper = crop_rows(canvas, 0, 620);
    // 下帧是另一页：行距不同、号行几乎被切光、宽度也不同，像素对不上但首带仍贴帧顶。
    Image other = blank_page(kWidth * 2, 620);
    paint_system(other, 8, 18, 24, 7);
    paint_system(other, 350, 18, 24, 8);
    std::vector<Image> frames{upper, other};
    const auto upper_bands = extract_bands(upper);
    const auto other_bands = extract_bands(other);
    REQUIRE(upper_bands.ok);
    REQUIRE(other_bands.ok);
    REQUIRE(upper_bands.bands.size() == 2);
    REQUIRE(other_bands.bands.size() == 2);
    REQUIRE(overlap_band_count(upper_bands, other_bands) == 0);
    CHECK(other_bands.bands.front().y0 <= 6);

    const StitchOutput out = run_stitch(frames);
    REQUIRE(out.pages.size() == 1);
    CHECK(count_warnings(out, "system_merge_uncertain") == 1);
    CHECK(count_warnings(out, "system_merged_across_frames") == 0);
    const aiaomr::purify::detail::StitchedPage& page = out.pages.front();
    CHECK(page.system_origins.empty());
    // 不丢内容：两帧 2+2 条系统都进了拼接页，sources 记录两帧。
    CHECK(page_bands(page.image).size() == 4);
    REQUIRE(page.sources.size() == 2);
    CHECK(page.sources[0] == 0);
    CHECK(page.sources[1] == 1);
}

TEST_CASE("system band: >6 线粘连 staff 块单独成带，不并入邻系统", "[purify][system][band]") {
    // 既有页首 staff→TAB 间距仅 ~1.78s 时会被块距并成 9 行 staff 块；它不能与下一系统合并。
    Image page = blank_page(400, 1900);
    for (int line = 0; line < 5; ++line) {
        paint_line(page, 100 + line * 45);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(page, 360 + line * 65);
    }
    for (int line = 0; line < 5; ++line) {
        paint_line(page, 1250 + line * 45);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(page, 1530 + line * 65);
    }
    const auto bands = detect_system_bands_by_spacing(to_gray(page));
    REQUIRE(bands.size() == 2);
    REQUIRE(bands[0].blocks.size() == 1);
    CHECK(bands[0].blocks[0].kind == aiaomr::common::RowKind::kStaff);
    CHECK(bands[0].blocks[0].centers.size() == 9);
    REQUIRE(bands[1].blocks.size() == 2);
    CHECK(bands[1].blocks[0].kind == aiaomr::common::RowKind::kStaff);
    CHECK(bands[1].blocks[1].kind == aiaomr::common::RowKind::kTab);
}
