// A4/P0-14：review 坐标帧与页面 x 单源（与 writers 共用 skeleton helper）。
// 锁：单行非零 staff_local_box（符号加一次 offset、rests 不加）；TAB 证据按 tab 读取帧；
// 多 staff 行 keep=true/false 均按裁片帧（keep=false 时 row.image 为空不能退回单行）。
#include <cstddef>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "review/review_internal.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace review_detail = aiaomr::cli::review_detail;

namespace {

common::Image make_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    return image;
}

skeleton::MeasureCrop single_row_crop() {
    skeleton::MeasureCrop crop;
    crop.index = 4;
    crop.system = 2;
    crop.box = common::Rect{100, 50, 400, 200};
    crop.image = make_image(400, 200);
    crop.deg = 20.0f;
    crop.staff_local_box = common::Rect{30, 7, 370, 200};
    crop.staff_image = make_image(370, 200);
    crop.tab_local_box = common::Rect{25, 40, 375, 150};
    crop.tab_image = make_image(375, 150);
    crop.tab_box = common::Rect{125, 90, 375, 150};
    crop.staff_lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
    return crop;
}

skeleton::MeasureCrop multi_row_crop(const common::Rect& row_local, bool keep_images) {
    skeleton::MeasureCrop crop;
    crop.index = 9;
    crop.system = 3;
    crop.box = common::Rect{100, 50, 400, 200};
    crop.image = make_image(400, 200);
    crop.deg = 20.0f;
    crop.staff_local_box = row_local;
    if (keep_images) {
        crop.staff_image = make_image(row_local.width, row_local.height);
    }
    for (int row_index = 0; row_index < 2; ++row_index) {
        skeleton::MeasureRow row;
        row.kind = skeleton::RowKind::kStaff;
        row.local_box = row_local;
        row.box =
            common::Rect{100 + row_local.x, 50 + row_local.y, row_local.width, row_local.height};
        row.lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
        if (keep_images) {
            row.image = make_image(row_local.width, row_local.height);
        }
        crop.rows.push_back(std::move(row));
    }
    return crop;
}

measure::StaffSymbols one_head_symbols(float cx, float cy) {
    measure::StaffSymbols symbols;
    measure::NoteHead head;
    head.cx = cx;
    head.cy = cy;
    head.box = common::Rect{static_cast<int>(cx) - 10, static_cast<int>(cy) - 6, 20, 12};
    head.fill = measure::NoteHeadFill::kFilled;
    symbols.noteheads.push_back(std::move(head));
    measure::Stem stem;
    stem.box = common::Rect{static_cast<int>(cx) + 8, static_cast<int>(cy) - 30, 2, 40};
    symbols.stems.push_back(std::move(stem));
    return symbols;
}

} // namespace

TEST_CASE("A4/P0-14: 单行非零 staff_local_box：符号加一次 offset、rests 只取裁片帧",
          "[cli][review][frame]") {
    const skeleton::MeasureCrop crop = single_row_crop();

    std::vector<int> systems;
    common::ReviewPage symbols_page;
    const measure::StaffSymbols symbols = one_head_symbols(40.0f, 86.0f);
    review_detail::append_staff_symbols(symbols_page, crop, symbols, &systems);
    REQUIRE(symbols_page.items.size() == 2);
    const common::ReviewItem& head_item = symbols_page.items[0];
    CHECK(head_item.kind == "staff_ellipse");
    // 符号在 staff 子图帧：页面 x = box.x + staff_local_box.x + head.box.x = 100+30+30。
    CHECK(head_item.bbox.x == 160);
    CHECK(head_item.bbox.y == 50 + 7 + 80);
    // 与 writers 同一页面 x 单源一致：bbox 中心 = skeleton::staff_page_x(crop, head.cx)。
    CHECK(head_item.bbox.x + head_item.bbox.width / 2.0 ==
          Catch::Approx(skeleton::staff_page_x(crop, 40.0)));
    CHECK(skeleton::staff_page_x(crop, 40.0) == Catch::Approx(170.0));
    const common::ReviewItem& stem_item = symbols_page.items[1];
    CHECK(stem_item.kind == "staff_line");
    CHECK(stem_item.bbox.x == 100 + 30 + 48);

    measure::MeasureData data;
    data.index = crop.index;
    measure::Evidence digit;
    digit.kind = "tab_digit";
    digit.box = common::Rect{10, 12, 8, 10};
    data.evidence.push_back(digit);
    measure::RestData rests;
    rests.index = crop.index;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kQuarter;
    rest.box = common::Rect{50, 90, 10, 10};
    rest.hook_boxes = {common::Rect{60, 95, 5, 5}};
    rest.dot_boxes = {common::Rect{66, 96, 3, 3}};
    rests.rests.push_back(rest);

    std::vector<int> measure_systems;
    common::ReviewPage measure_page;
    review_detail::append_measure_items(measure_page, crop, &data, &rests, &measure_systems);
    REQUIRE(measure_page.items.size() == 4);
    const common::ReviewItem& digit_item = measure_page.items[0];
    CHECK(digit_item.kind == "tab_digit");
    // TAB 证据在 tab 读取帧：tab_page_frame.x = 100+25 = 125；pad = round(0.1*20) = 2。
    CHECK(digit_item.bbox.x == 125 + 10 - 2);
    CHECK(digit_item.bbox.y == 90 + 12 - 2);
    const double digit_center = digit_item.bbox.x + digit_item.bbox.width / 2.0;
    CHECK(digit_center == Catch::Approx(skeleton::tab_page_x(crop, (10.0 + 8.0 / 2.0) / 375.0)));

    const common::ReviewItem& rest_item = measure_page.items[1];
    CHECK(rest_item.kind == "rest");
    // rests 在 crop.image 帧：只加 box（100,50），不能加 staff_local_box（否则到 178,145）。
    CHECK(rest_item.bbox.x == 100 + 50 - 2);
    CHECK(rest_item.bbox.y == 50 + 90 - 2);
    const common::ReviewItem& hook_item = measure_page.items[2];
    CHECK(hook_item.kind == "rest_hook");
    CHECK(hook_item.bbox.x == 100 + 60 - 2);
    CHECK(hook_item.bbox.y == 50 + 95 - 2);
    const common::ReviewItem& dot_item = measure_page.items[3];
    CHECK(dot_item.kind == "glyph");
    CHECK(dot_item.bbox.x == 100 + 66 - 2);
    CHECK(dot_item.bbox.y == 50 + 96 - 2);
}

TEST_CASE("A4/P0-13: 多 staff 行 review 页面 x 按裁片帧（keep=true / keep=false 一致）",
          "[cli][review][frame]") {
    const common::Rect row_local{12, 0, 388, 200};
    const measure::StaffSymbols symbols = one_head_symbols(50.0f, 86.0f);
    measure::RestData rests;
    rests.index = 9;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kQuarter;
    rest.box = common::Rect{60, 90, 10, 10};
    rests.rests.push_back(rest);

    SECTION("keep=true：row.image 非空") {
        const skeleton::MeasureCrop crop = multi_row_crop(row_local, true);
        REQUIRE_FALSE(crop.rows[0].image.empty());
        std::vector<int> systems;
        common::ReviewPage page;
        review_detail::append_staff_symbols(page, crop, symbols, &systems);
        REQUIRE(page.items.size() == 2);
        // 多行合并后符号已在裁片帧：页面 x = box.x + head.box.x = 100+40。
        CHECK(page.items[0].bbox.x == 140);
        CHECK(page.items[0].bbox.x + page.items[0].bbox.width / 2.0 ==
              Catch::Approx(skeleton::staff_page_x(crop, 50.0)));
        CHECK(skeleton::staff_page_x(crop, 50.0) == Catch::Approx(150.0));
        common::ReviewPage measure_page;
        review_detail::append_measure_items(measure_page, crop, nullptr, &rests, &systems);
        REQUIRE(measure_page.items.size() == 1);
        CHECK(measure_page.items[0].bbox.x == 100 + 60 - 2);
    }
    SECTION("keep=false：row.image 为空仍按多行，不退回单行 offset") {
        const skeleton::MeasureCrop crop = multi_row_crop(row_local, false);
        REQUIRE(crop.rows[0].image.empty());
        std::vector<int> systems;
        common::ReviewPage page;
        review_detail::append_staff_symbols(page, crop, symbols, &systems);
        REQUIRE(page.items.size() == 2);
        CHECK(page.items[0].bbox.x == 140);
        CHECK(page.items[0].bbox.x + page.items[0].bbox.width / 2.0 ==
              Catch::Approx(skeleton::staff_page_x(crop, 50.0)));
        CHECK(skeleton::staff_page_x(crop, 50.0) == Catch::Approx(150.0));
        common::ReviewPage measure_page;
        review_detail::append_measure_items(measure_page, crop, nullptr, &rests, &systems);
        REQUIRE(measure_page.items.size() == 1);
        CHECK(measure_page.items[0].bbox.x == 100 + 60 - 2);
    }
}

TEST_CASE("A4: 单行缺 staff_local_box 时 review 偏移为 0", "[cli][review][frame]") {
    skeleton::MeasureCrop crop = single_row_crop();
    crop.staff_local_box = {};
    std::vector<int> systems;
    common::ReviewPage page;
    const measure::StaffSymbols symbols = one_head_symbols(40.0f, 86.0f);
    review_detail::append_staff_symbols(page, crop, symbols, &systems);
    REQUIRE(page.items.size() == 2);
    CHECK(page.items[0].bbox.x == 100 + 30);
    CHECK(page.items[0].bbox.x + page.items[0].bbox.width / 2.0 ==
          Catch::Approx(skeleton::staff_page_x(crop, 40.0)));
}
