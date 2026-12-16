// A4：MeasureCrop 显式输入投影与坐标 helper（measure_crop_input / measure_neighbor / 页面 x）。
// 纯值测试：锁字段映射、相邻对几何、staff/TAB 帧口径与 keep=false 多行判定（不依赖页面样本）。
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;

namespace {

common::Image make_image(int width, int height, int channels, uint8_t fill) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = channels;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
                            static_cast<std::size_t>(channels),
                        fill);
    return image;
}

bool same_image(const common::Image& left, const common::Image& right) {
    return left.width == right.width && left.height == right.height &&
           left.channels == right.channels && left.pixels == right.pixels;
}

skeleton::MeasureRow make_row(skeleton::RowKind kind, const common::Rect& local_box,
                              bool keep_image, std::vector<float> lines) {
    skeleton::MeasureRow row;
    row.kind = kind;
    row.box = common::Rect{100 + local_box.x, 50 + local_box.y, local_box.width, local_box.height};
    row.local_box = local_box;
    row.lines = std::move(lines);
    if (keep_image) {
        row.image = make_image(local_box.width, local_box.height, 1, 200);
    }
    return row;
}

const std::vector<float> kStaffLines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
const std::vector<float> kTabLines = {20.0f, 40.0f, 60.0f, 80.0f};

} // namespace

TEST_CASE("A4: measure_crop_input 显式复制契约字段（含 box/time_*/multi_rest_count）",
          "[skeleton][contract]") {
    skeleton::MeasureCrop crop;
    crop.index = 7;
    crop.page = 2;
    crop.system = 5;
    crop.printed = 42;
    crop.box = common::Rect{100, 50, 400, 200};
    crop.image = make_image(400, 200, 3, 250);
    crop.staff_image = make_image(370, 100, 3, 240);
    crop.tab_image = make_image(375, 90, 3, 230);
    crop.slide_margin_left = make_image(10, 90, 3, 220);
    crop.slide_margin_right = make_image(12, 90, 3, 210);
    crop.staff_local_box = common::Rect{30, 7, 370, 100};
    crop.tab_local_box = common::Rect{25, 110, 375, 90};
    crop.deg = 17.5f;
    crop.staff_lines = kStaffLines;
    crop.tab_lines = kTabLines;
    crop.rows.push_back(
        make_row(skeleton::RowKind::kStaff, crop.staff_local_box, true, kStaffLines));
    crop.rows.push_back(make_row(skeleton::RowKind::kTab, crop.tab_local_box, false, kTabLines));
    crop.glyph_exclusions = {common::Rect{5, 6, 7, 8}, common::Rect{9, 10, 11, 12}};
    crop.time_beats = 3;
    crop.time_beat_type = 8;
    crop.time_source = skeleton::TimeSigSource::kChange;
    crop.multi_rest_count = 4;
    crop.header_clipped = true;
    crop.tab_box = common::Rect{125, 160, 375, 90};

    const skeleton::MeasureInput input = skeleton::measure_crop_input(crop);
    CHECK(input.index == 7);
    CHECK(input.box.x == 100);
    CHECK(input.box.y == 50);
    CHECK(input.box.width == 400);
    CHECK(input.box.height == 200);
    CHECK(same_image(input.image, crop.image));
    CHECK(same_image(input.staff_image, crop.staff_image));
    CHECK(same_image(input.tab_image, crop.tab_image));
    CHECK(same_image(input.slide_margin_left, crop.slide_margin_left));
    CHECK(same_image(input.slide_margin_right, crop.slide_margin_right));
    CHECK(input.staff_local_box.x == 30);
    CHECK(input.staff_local_box.y == 7);
    CHECK(input.staff_local_box.width == 370);
    CHECK(input.staff_local_box.height == 100);
    CHECK(input.tab_local_box.x == 25);
    CHECK(input.tab_local_box.y == 110);
    CHECK(input.tab_local_box.width == 375);
    CHECK(input.tab_local_box.height == 90);
    CHECK(input.deg == Catch::Approx(17.5f));
    CHECK(input.staff_lines == kStaffLines);
    CHECK(input.tab_lines == kTabLines);
    REQUIRE(input.rows.size() == 2);
    CHECK(input.rows[0].kind == skeleton::RowKind::kStaff);
    CHECK(input.rows[0].local_box.x == 30);
    CHECK(input.rows[0].lines == kStaffLines);
    CHECK_FALSE(input.rows[0].image.empty());
    CHECK(input.rows[1].kind == skeleton::RowKind::kTab);
    CHECK(input.rows[1].image.empty());
    CHECK(input.rows[1].local_box.y == 110);
    REQUIRE(input.glyph_exclusions.size() == 2);
    CHECK(input.glyph_exclusions[0].x == 5);
    CHECK(input.glyph_exclusions[1].x == 9);
    // A4：time_*/multi_rest_count 是真实契约字段（A2 起显式传入），不是纯视图。
    CHECK(input.time_beats == 3);
    CHECK(input.time_beat_type == 8);
    CHECK(input.time_source == skeleton::TimeSigSource::kChange);
    CHECK(input.multi_rest_count == 4);
    // 投影不修改源裁片。
    CHECK(crop.index == 7);
    CHECK(crop.page == 2);
}

TEST_CASE("A4: measure_neighbor 给出相邻对几何（same_system/gap/overlap/min_height）",
          "[skeleton][contract]") {
    skeleton::MeasureCrop left;
    left.page = 0;
    left.system = 2;
    left.box = common::Rect{100, 50, 200, 100};
    left.deg = 20.0f;
    skeleton::MeasureCrop right;
    right.page = 0;
    right.system = 2;
    right.box = common::Rect{304, 60, 180, 100};

    SECTION("同页同系统：gap=右框左缘-左框右缘，overlap=纵向重叠，min_height=较小高度") {
        const skeleton::MeasureNeighbor pair = skeleton::measure_neighbor(left, right);
        CHECK(pair.same_system);
        CHECK(pair.gap_px == 4);      // 304 - 300
        CHECK(pair.overlap_px == 90); // min(150, 160) - max(50, 60)
        CHECK(pair.min_height_px == 100);
    }
    SECTION("同页不同 system 不算同系统") {
        right.system = 3;
        CHECK_FALSE(skeleton::measure_neighbor(left, right).same_system);
    }
    SECTION("不同页即使 system 相同也不算同系统") {
        right.page = 1;
        CHECK_FALSE(skeleton::measure_neighbor(left, right).same_system);
    }
    SECTION("右格左移时 gap 为负（重叠）") {
        right.box.x = 290;
        CHECK(skeleton::measure_neighbor(left, right).gap_px == -10);
    }
    SECTION("纵向不重叠时 overlap 为负，由 measure 的半高门槛拒绝") {
        right.box.y = 200;
        CHECK(skeleton::measure_neighbor(left, right).overlap_px == -50);
    }
}

TEST_CASE("A4: staff_frame_offset/staff_page_x 单行按 staff_local_box、多行按裁片帧",
          "[skeleton][contract][frame]") {
    skeleton::MeasureCrop crop;
    crop.box = common::Rect{100, 50, 400, 200};
    crop.image = make_image(400, 200, 1, 255);
    crop.staff_image = make_image(370, 200, 1, 255);
    crop.staff_local_box = common::Rect{30, 7, 370, 200};
    crop.staff_lines = kStaffLines;

    SECTION("legacy 单行（rows 为空）") {
        const skeleton::StaffFrame frame = skeleton::staff_frame_offset(crop);
        CHECK(frame.x == 30);
        CHECK(frame.y == 7);
        CHECK(skeleton::staff_page_x(crop, 12.5) == Catch::Approx(142.5)); // 100 + 30 + 12.5
    }
    SECTION("rows 单 staff 行仍按 staff 子图帧") {
        crop.rows.push_back(
            make_row(skeleton::RowKind::kStaff, crop.staff_local_box, true, kStaffLines));
        const skeleton::StaffFrame frame = skeleton::staff_frame_offset(crop);
        CHECK(frame.x == 30);
        CHECK(frame.y == 7);
        CHECK(skeleton::staff_page_x(crop, 12.5) == Catch::Approx(142.5));
    }
    SECTION("多 staff 行（keep=true）：符号已换算回裁片帧，偏移为 0") {
        crop.rows.push_back(
            make_row(skeleton::RowKind::kStaff, crop.staff_local_box, true, kStaffLines));
        crop.rows.push_back(
            make_row(skeleton::RowKind::kStaff, crop.staff_local_box, true, kStaffLines));
        const skeleton::StaffFrame frame = skeleton::staff_frame_offset(crop);
        CHECK(frame.x == 0);
        CHECK(frame.y == 0);
        CHECK(skeleton::staff_page_x(crop, 12.5) == Catch::Approx(112.5)); // 100 + 0 + 12.5
    }
    SECTION("多 staff 行（keep=false：row.image 为空但 local_box 在）：仍按多行，不退回单行偏移") {
        crop.rows.push_back(
            make_row(skeleton::RowKind::kStaff, crop.staff_local_box, false, kStaffLines));
        crop.rows.push_back(
            make_row(skeleton::RowKind::kStaff, crop.staff_local_box, false, kStaffLines));
        REQUIRE(crop.rows[0].image.empty());
        const skeleton::StaffFrame frame = skeleton::staff_frame_offset(crop);
        CHECK(frame.x == 0);
        CHECK(frame.y == 0);
        CHECK(skeleton::staff_page_x(crop, 12.5) == Catch::Approx(112.5));
    }
    SECTION("staff+TAB 行只有 1 个 staff 行：仍是单行 staff 帧") {
        crop.rows.push_back(
            make_row(skeleton::RowKind::kStaff, crop.staff_local_box, true, kStaffLines));
        crop.rows.push_back(
            make_row(skeleton::RowKind::kTab, common::Rect{0, 120, 400, 80}, true, kTabLines));
        CHECK(skeleton::staff_frame_offset(crop).x == 30);
        CHECK(skeleton::staff_frame_offset(crop).y == 7);
    }
    SECTION("staff_local_box 缺省（空）：偏移 0") {
        crop.staff_local_box = {};
        const skeleton::StaffFrame frame = skeleton::staff_frame_offset(crop);
        CHECK(frame.x == 0);
        CHECK(frame.y == 0);
        CHECK(skeleton::staff_page_x(crop, 12.5) == Catch::Approx(112.5));
    }
    SECTION("lines<2 的 staff 行不计入可读 staff 行") {
        skeleton::MeasureRow first =
            make_row(skeleton::RowKind::kStaff, crop.staff_local_box, false, {10.0f});
        skeleton::MeasureRow second =
            make_row(skeleton::RowKind::kStaff, crop.staff_local_box, false, {10.0f});
        crop.rows.push_back(std::move(first));
        crop.rows.push_back(std::move(second));
        CHECK(skeleton::staff_frame_offset(crop).x == 30);
    }
}

TEST_CASE("A4: tab_page_frame/tab_page_x 按 TAB 读取宽（tab_image→tab_local_box→crop.image）",
          "[skeleton][contract][frame]") {
    skeleton::MeasureCrop crop;
    crop.box = common::Rect{100, 50, 400, 200};
    crop.image = make_image(400, 200, 1, 255);
    crop.tab_local_box = common::Rect{25, 110, 375, 90};
    crop.tab_box = common::Rect{125, 160, 375, 90}; // 页面坐标；helper 口径不依赖它

    SECTION("keep=true：用 tab_image 宽") {
        crop.tab_image = make_image(375, 90, 1, 255);
        const common::Rect frame = skeleton::tab_page_frame(crop);
        CHECK(frame.x == 125);
        CHECK(frame.y == 160);
        CHECK(frame.width == 375);
        CHECK(frame.height == 90);
        CHECK(skeleton::tab_page_x(crop, 0.5) == Catch::Approx(312.5)); // 125 + 0.5*375
    }
    SECTION("keep=false：tab_image 空，用 tab_local_box 宽") {
        REQUIRE(crop.tab_image.empty());
        const common::Rect frame = skeleton::tab_page_frame(crop);
        CHECK(frame.x == 125);
        CHECK(frame.y == 160);
        CHECK(frame.width == 375);
        CHECK(frame.height == 90);
        CHECK(skeleton::tab_page_x(crop, 0.5) == Catch::Approx(312.5));
    }
    SECTION("无 TAB 行（两框均空）：整格帧，用 image 宽") {
        crop.tab_local_box = {};
        crop.tab_box = {};
        const common::Rect frame = skeleton::tab_page_frame(crop);
        CHECK(frame.x == 100);
        CHECK(frame.y == 50);
        CHECK(frame.width == 400);
        CHECK(frame.height == 200);
        CHECK(skeleton::tab_page_x(crop, 0.5) == Catch::Approx(300.0)); // 100 + 0.5*400
    }
    SECTION("tab_image 与 local_box 宽度不同时以 tab_image 为准（measure 读取宽）") {
        crop.tab_image = make_image(360, 90, 1, 255);
        const common::Rect frame = skeleton::tab_page_frame(crop);
        CHECK(frame.width == 360);
        CHECK(skeleton::tab_page_x(crop, 0.5) == Catch::Approx(305.0)); // 125 + 180
    }
    SECTION("tab_box 是 review 视图，与 helper 口径解耦") {
        crop.tab_image = make_image(375, 90, 1, 255);
        crop.tab_box = common::Rect{999, 999, 10, 10};
        const common::Rect frame = skeleton::tab_page_frame(crop);
        CHECK(frame.x == 125);
        CHECK(frame.width == 375);
    }
}
