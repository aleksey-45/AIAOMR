// repeat 边界回归：内部和弦符干+附点不得冒充左缘 repeat_start；repeat 装饰按真实 ink 落空白列。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <initializer_list>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../api/internal.hpp"
#include "../support.hpp"
#include "../../system/marks/marks.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;

namespace {

constexpr double kCut = 128.0;

void draw_rect(detail::Gray& gray, int x0, int x1, int y0, int y1, uint8_t ink = 0) {
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            test_support::plot(gray, x, y, ink);
        }
    }
}

void draw_vline(detail::Gray& gray, int x, int width, int y0, int y1) {
    draw_rect(gray, x, x + width, y0, y1, 0);
}

void draw_note(detail::Gray& gray, int x, int y) {
    draw_rect(gray, x, x + 12, y, y + 16, 0);
}

void draw_deg10_dots(detail::Gray& gray, int x) {
    for (int column = 0; column < 2; ++column) {
        draw_rect(gray, x + column * 4, x + column * 4 + 4, 53, 57, 0);
        draw_rect(gray, x + column * 4, x + column * 4 + 4, 63, 67, 0);
    }
}

void draw_deg20_dots(detail::Gray& gray, int x) {
    for (int column = 0; column < 2; ++column) {
        draw_rect(gray, x + column * 4, x + column * 4 + 4, 68, 72, 0);
        draw_rect(gray, x + column * 4, x + column * 4 + 4, 88, 92, 0);
    }
}

void draw_deg20_staff(detail::Gray& gray, int x0, int x1) {
    for (const int y : {40, 60, 80, 100, 120}) {
        draw_rect(gray, x0, x1, y, y + 1, 0);
    }
}

detail::SystemCore make_deg10_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 150;
    system.deg = 10.0f;
    system.staff_lines = {40.0f, 50.0f, 60.0f, 70.0f, 80.0f};
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.lines = system.staff_lines;
    system.rows.push_back(row);
    return system;
}

detail::SystemCore make_deg20_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 180;
    system.deg = 20.0f;
    system.staff_lines = {40.0f, 60.0f, 80.0f, 100.0f, 120.0f};
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.lines = system.staff_lines;
    system.rows.push_back(row);
    return system;
}

detail::StructureMarks detect_bars(detail::Gray& gray, const detail::SystemCore& system,
                                   std::initializer_list<int> right_edges) {
    std::vector<common::Rect> boxes;
    int x = 20;
    for (const int x1 : right_edges) {
        boxes.push_back(common::Rect{x, 30, x1 - x, 100});
        x = x1;
    }
    const skeleton::SkeletonThresholds thresholds;
    detail::StructureMarks marks;
    detail::detect_barlines(gray, system, boxes, kCut, thresholds, marks);
    return marks;
}

bool has_repeat_start(const detail::StructureMarks& marks) {
    for (const detail::BarlineHit& hit : marks.barlines) {
        if (hit.kind == skeleton::BarlineKind::kRepeatStart) {
            return true;
        }
    }
    return false;
}

bool has_hit(const detail::StructureMarks& marks, int box, skeleton::BarlineKind kind,
             bool left_edge) {
    for (const detail::BarlineHit& hit : marks.barlines) {
        if (hit.box == box && hit.kind == kind && hit.left_edge == left_edge) {
            return true;
        }
    }
    return false;
}

// 用 build_measure_cell 跑一格裁片（页图=gray，单 staff 行），返回数据与窗口像素供断言。
struct BuiltCell {
    skeleton::MeasureCrop measure;
    skeleton::MeasureCropImages images;
};

BuiltCell build_cell(const detail::Gray& gray, const detail::SystemCore& system,
                     const std::vector<common::Rect>& boxes, const detail::StructureMarks& marks,
                     const detail::HeaderCut& header_cut, std::size_t box_index) {
    common::Image page_image;
    page_image.width = gray.width;
    page_image.height = gray.height;
    page_image.channels = 1;
    page_image.pixels = gray.pixels;
    const detail::PrintedChain printed;
    const skeleton::SkeletonThresholds thresholds;
    const detail::CellContext ctx{gray,        page_image, system,  marks,  printed, boxes,
                                  header_cut,  thresholds, kCut,    0,      1,       0,
                                  gray.height, true,       nullptr, nullptr};
    skeleton::SkeletonResult result;
    BuiltCell cell;
    int measure_index = 1;
    int expected_printed = 0;
    const bool ok = detail::build_measure_cell(ctx, box_index, measure_index, expected_printed,
                                               result, cell.measure, cell.images);
    REQUIRE(ok);
    return cell;
}

bool image_has_ink_in_columns(const common::Image& image, int x0, int x1) {
    for (int y = 0; y < image.height; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (image.pixels[static_cast<std::size_t>(y) * image.width + x] < 128) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

TEST_CASE("skeleton marks: 非边界 repeat 只认系统首格 barline+dots 结构证据",
          "[skeleton][marks][task-11]") {
    const detail::SystemCore system = make_deg10_system();

    SECTION("内部格：单条和弦符干+附点不是左缘 repeat_start") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        draw_vline(gray, 109, 3, 40, 81);
        draw_vline(gray, 199, 3, 40, 81);
        draw_vline(gray, 146, 3, 40, 81); // 盒1 内部和弦符干（单条细竖线）
        draw_deg10_dots(gray, 152);       // 其右侧附点（落在 repeat 圆点窗与行位）
        const detail::StructureMarks marks = detect_bars(gray, system, {110, 200});
        CHECK(!has_repeat_start(marks));
        REQUIRE(marks.barlines.size() == 2);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kSingle, false));
        CHECK(has_hit(marks, 1, skeleton::BarlineKind::kSingle, false));
    }

    SECTION("系统首格：单条细竖线+附点仍不算 repeat_start（缺 barline 结构）") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        draw_vline(gray, 60, 3, 40, 81); // 宽 3px@deg10=0.3deg < thick_line_deg 0.35
        draw_deg10_dots(gray, 66);
        const detail::StructureMarks marks = detect_bars(gray, system, {110});
        CHECK(!has_repeat_start(marks));
        CHECK(marks.barlines.empty());
    }

    SECTION("系统首格：双线 |:（细+粗）+ 右侧附点仍归首格左缘") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        draw_vline(gray, 53, 2, 40, 81);
        draw_vline(gray, 57, 4, 40, 81);
        draw_deg10_dots(gray, 64);
        const detail::StructureMarks marks = detect_bars(gray, system, {110});
        REQUIRE(marks.barlines.size() == 1);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kRepeatStart, true));
        CHECK(marks.warnings.empty());
    }

    SECTION("系统首格：并成一条的粗 |: 笔画（>= thick_line_deg）+ 附点同样保留") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        draw_vline(gray, 60, 4, 40, 81); // 4px@deg10=0.4deg >= thick_line_deg 0.35
        draw_deg10_dots(gray, 67);
        const detail::StructureMarks marks = detect_bars(gray, system, {110});
        REQUIRE(marks.barlines.size() == 1);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kRepeatStart, true));
    }
}

TEST_CASE("skeleton measure_cell: repeat 装饰按真实 ink 落空白列，不固定硬切、不切首音",
          "[skeleton][measure_cell][task-11]") {
    const detail::SystemCore system = make_deg20_system();

    SECTION("左侧 |:：圆点后空白列裁剪，首个音符保留") {
        // 盒 0 raw 左缘 20；|: 装饰 20..43；圆点后空白 44..56；首音 57..68。
        detail::Gray gray = test_support::blank_page(320, 240, 255);
        draw_deg20_staff(gray, 20, 310);
        draw_vline(gray, 20, 6, 40, 121); // thick
        draw_vline(gray, 30, 3, 40, 121); // thin
        draw_deg20_dots(gray, 36);
        draw_note(gray, 57, 73);
        detail::StructureMarks marks;
        marks.barlines.push_back({0, skeleton::BarlineKind::kRepeatStart, true});
        const std::vector<common::Rect> boxes{common::Rect{20, 20, 280, 160}};
        const detail::HeaderCut header_cut;
        const BuiltCell cell = build_cell(gray, system, boxes, marks, header_cut, 0);
        CHECK(cell.measure.box.x == 45); // 旧固定 repeat_trim=40 会切到 60（吃首音 57..）
        CHECK(cell.measure.box.x < 57);
        CHECK(cell.measure.rows[0].box.x == 45);
        CHECK(image_has_ink_in_columns(cell.images.image, 12, 24)); // 首音 local x 12..23
    }

    SECTION("右侧 :|：圆点后空白列裁剪，圆点清除且末音保留") {
        // 盒 0 raw 右缘 300；末音 250..262；|: 圆点 274..281、细线 286..288、粗线 296..301。
        detail::Gray gray = test_support::blank_page(320, 240, 255);
        draw_deg20_staff(gray, 20, 310);
        draw_note(gray, 250, 73);
        draw_deg20_dots(gray, 274);
        draw_vline(gray, 286, 3, 40, 121);
        draw_vline(gray, 296, 6, 40, 121);
        detail::StructureMarks marks;
        marks.barlines.push_back({0, skeleton::BarlineKind::kRepeatEnd, false});
        const std::vector<common::Rect> boxes{common::Rect{20, 20, 280, 160}};
        const detail::HeaderCut header_cut;
        const BuiltCell cell = build_cell(gray, system, boxes, marks, header_cut, 0);
        CHECK(cell.measure.box.x1() == 273); // 旧固定 40 会裁到 260（切末音 260..262）
        CHECK(cell.measure.rows[0].box.x1() == 273);
        CHECK(image_has_ink_in_columns(cell.images.image, 226, 240)); // 末音 local x 230..242 内
        CHECK(cell.measure.box.x1() > 262);
    }

    SECTION("系统首 |: 在 header 切线之后按实际 ink 清圆点，首音保留") {
        // 盒 0 raw 左缘 20，header 切线 30；|: 装饰 60..83；空白 84..109；首音 110..121。
        detail::Gray gray = test_support::blank_page(320, 240, 255);
        draw_deg20_staff(gray, 20, 310);
        draw_vline(gray, 60, 6, 40, 121);
        draw_vline(gray, 70, 3, 40, 121);
        draw_deg20_dots(gray, 76);
        draw_note(gray, 110, 73);
        detail::StructureMarks marks;
        marks.barlines.push_back({0, skeleton::BarlineKind::kRepeatStart, true});
        const std::vector<common::Rect> boxes{common::Rect{20, 20, 280, 160}};
        detail::HeaderCut header_cut;
        header_cut.header_clipped = true;
        header_cut.row_cut_x = {30};
        const BuiltCell cell = build_cell(gray, system, boxes, marks, header_cut, 0);
        CHECK(cell.measure.box.x == 84); // 旧固定 40 只到 60，圆点 76..83 留在格内
        CHECK(cell.measure.rows[0].box.x == 84);
        CHECK(cell.measure.box.x < 110);
        CHECK(image_has_ink_in_columns(cell.images.image, 26, 38)); // 首音 local x 26..37
    }

    SECTION("M21 型：内部和弦符干+附点不记 repeat_start，首和弦保留在 raw 左缘") {
        // 盒 0 [20,200) / 盒 1 [200,400)；盒 1 内和弦符干 255..258 + 附点 262..269。
        detail::Gray gray = test_support::blank_page(420, 240, 255);
        draw_deg20_staff(gray, 20, 410);
        draw_vline(gray, 197, 6, 40, 121);
        draw_vline(gray, 397, 6, 40, 121);
        draw_note(gray, 228, 73);          // 首和弦（首音符块 228..249）
        draw_vline(gray, 255, 4, 40, 121); // 和弦符干（贯穿 staff 带）
        draw_deg20_dots(gray, 262);        // 和弦附点
        const std::vector<common::Rect> boxes{common::Rect{20, 20, 180, 160},
                                              common::Rect{200, 20, 200, 160}};
        const skeleton::SkeletonThresholds thresholds;
        detail::StructureMarks marks;
        detail::detect_barlines(gray, system, boxes, kCut, thresholds, marks);
        CHECK(!has_repeat_start(marks));
        REQUIRE(marks.barlines.size() == 2);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kSingle, false));
        CHECK(has_hit(marks, 1, skeleton::BarlineKind::kSingle, false));
        const detail::HeaderCut header_cut;
        const BuiltCell cell = build_cell(gray, system, boxes, marks, header_cut, 1);
        CHECK(cell.measure.box.x == 200); // 旧假 repeat 会把左缘硬切到 240
        CHECK(cell.measure.box.x < 228);
        CHECK(cell.measure.rows[0].box.x == 200);
        CHECK(image_has_ink_in_columns(cell.images.image, 28, 50)); // 首和弦 local x 28..49
    }
}
