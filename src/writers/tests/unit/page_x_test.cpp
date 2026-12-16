// A4：writers 的页面 x 统一消费 skeleton 单源 helper（staff/rest/TAB），数值与 review 同口径。
// 锁：单行非零 staff_local_box、多 staff 行 keep=true/false、rest 取裁片帧、TAB 读取宽优先级。
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../score_doc/rhythm_internal.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::writers::detail;

namespace {

common::Image make_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return image;
}

measure::StaffSymbols one_head_symbols(float cx) {
    measure::StaffSymbols symbols;
    measure::NoteHead head;
    head.cx = cx;
    head.cy = 86.0f;
    head.box = common::Rect{static_cast<int>(cx) - 10, 80, 20, 12};
    head.fill = measure::NoteHeadFill::kFilled;
    symbols.noteheads.push_back(std::move(head));
    measure::Stem stem;
    stem.notehead_indices = {0};
    stem.beam_layers = 1;
    stem.flag_hooks = 0;
    symbols.stems.push_back(std::move(stem));
    return symbols;
}

double first_event_x(const skeleton::MeasureCrop& crop, const measure::RestData* rests) {
    const measure::StaffSymbols symbols =
        rests == nullptr ? one_head_symbols(40.0f) : measure::StaffSymbols{};
    int unknown = 0;
    int doubles = 0;
    detail::PitchContext pitch_context;
    const std::vector<detail::RhythmEvent> events =
        detail::collect_events(crop, symbols, rests, pitch_context, 3840, &unknown, &doubles);
    return events.empty() ? -1.0 : events.front().x;
}

skeleton::MeasureCrop base_crop() {
    skeleton::MeasureCrop crop;
    crop.index = 3;
    crop.box = common::Rect{100, 50, 400, 200};
    crop.image = make_image(400, 200);
    crop.deg = 20.0f;
    crop.staff_lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
    return crop;
}

} // namespace

TEST_CASE("A4: writers staff 事件 x 与 skeleton 单源一致（单行非零 staff_local_box）",
          "[writers][frame]") {
    skeleton::MeasureCrop crop = base_crop();
    crop.staff_local_box = common::Rect{30, 7, 370, 200};
    crop.staff_image = make_image(370, 200);
    const double x = first_event_x(crop, nullptr);
    CHECK(x == Catch::Approx(170.0)); // 100 + 30 + 40（staff 子图帧）
    CHECK(x == Catch::Approx(skeleton::staff_page_x(crop, 40.0)));
}

TEST_CASE("A4: writers staff 事件 x 多 staff 行按裁片帧（keep=true / keep=false 一致）",
          "[writers][frame]") {
    skeleton::MeasureCrop crop = base_crop();
    const common::Rect row_local{12, 0, 388, 200};
    crop.staff_local_box = row_local;
    crop.staff_image = make_image(row_local.width, row_local.height);
    skeleton::MeasureRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.local_box = row_local;
    row.box = common::Rect{112, 50, 388, 200};
    row.lines = crop.staff_lines;
    crop.rows.push_back(row);
    crop.rows.push_back(row);

    SECTION("keep=true：row.image 非空") {
        for (skeleton::MeasureRow& item : crop.rows) {
            item.image = make_image(row_local.width, row_local.height);
        }
        const double x = first_event_x(crop, nullptr);
        CHECK(x == Catch::Approx(140.0)); // 100 + 0 + 40（符号已换算回裁片帧）
        CHECK(x == Catch::Approx(skeleton::staff_page_x(crop, 40.0)));
    }
    SECTION("keep=false：row.image 为空仍判多行，不加 staff_local_box") {
        REQUIRE(crop.rows[0].image.empty());
        const double x = first_event_x(crop, nullptr);
        CHECK(x == Catch::Approx(140.0));
        CHECK(x == Catch::Approx(skeleton::staff_page_x(crop, 40.0)));
    }
}

TEST_CASE("A4: writers 休止 x 取裁片帧，不加 staff_local_box 偏移", "[writers][frame]") {
    skeleton::MeasureCrop crop = base_crop();
    crop.staff_local_box = common::Rect{30, 7, 370, 200};
    crop.staff_image = make_image(370, 200);
    measure::RestData rests;
    rests.index = crop.index;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kQuarter;
    rest.box = common::Rect{50, 90, 10, 10};
    rests.rests.push_back(rest);
    const double x = first_event_x(crop, &rests);
    // 100 + 50 + 5；加 staff_local_box.x 会错到 185。
    CHECK(x == Catch::Approx(155.0));
}

TEST_CASE("A4: writers TAB 列页面 x 与 skeleton 单源一致（tab_image→tab_local_box→crop.image）",
          "[writers][frame]") {
    skeleton::MeasureCrop crop = base_crop();
    crop.tab_local_box = common::Rect{25, 40, 375, 150};
    crop.tab_box = common::Rect{125, 90, 375, 150};
    measure::TabColumn column;
    column.x_ratio = 0.5f;
    const std::vector<detail::RhythmEvent> events = {};

    SECTION("keep=true：tab_image 宽") {
        crop.tab_image = make_image(375, 150);
        const double x = detail::tab_column_page_x(crop, 0.5);
        CHECK(x == Catch::Approx(312.5)); // 125 + 0.5*375
        CHECK(x == Catch::Approx(skeleton::tab_page_x(crop, 0.5)));
        const detail::ColumnAlignment aligned =
            detail::align_events_to_columns(crop, {column}, events, 6.0);
        REQUIRE(aligned.x.size() == 1);
        CHECK(aligned.x[0] == Catch::Approx(x));
    }
    SECTION("keep=false：tab_image 空，用 tab_local_box 宽") {
        REQUIRE(crop.tab_image.empty());
        const double x = detail::tab_column_page_x(crop, 0.5);
        CHECK(x == Catch::Approx(312.5));
        CHECK(x == Catch::Approx(skeleton::tab_page_x(crop, 0.5)));
        const detail::ColumnAlignment aligned =
            detail::align_events_to_columns(crop, {column}, events, 6.0);
        REQUIRE(aligned.x.size() == 1);
        CHECK(aligned.x[0] == Catch::Approx(x));
    }
    SECTION("无 TAB 行（tab_local_box 空）：退整格 image 宽，不加 tab_box") {
        crop.tab_local_box = {};
        crop.tab_box = {};
        const double x = detail::tab_column_page_x(crop, 0.5);
        CHECK(x == Catch::Approx(300.0)); // 100 + 0.5*400
        CHECK(x == Catch::Approx(skeleton::tab_page_x(crop, 0.5)));
    }
}
