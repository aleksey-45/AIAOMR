// marks 的 detect_barlines 边界归属回归（直接/双线/终止线/反复起止）。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <initializer_list>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../system/marks/marks.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;

namespace {

constexpr double kCut = 128.0;

void draw_bar(detail::Gray& gray, int x, int width, int y0, int y1, uint8_t ink = 0) {
    for (int xx = x; xx < x + width; ++xx) {
        for (int y = y0; y < y1; ++y) {
            test_support::plot(gray, xx, y, ink);
        }
    }
}

void draw_dot(detail::Gray& gray, int x, int y, int size = 4) {
    draw_bar(gray, x, size, y, y + size);
}

// 一列两个圆点：中心恰好落在 1.5/2.5deg 行（staff_top=40、deg=10 → y=55/65）。
void draw_dot_column(detail::Gray& gray, int x) {
    draw_dot(gray, x, 53);
    draw_dot(gray, x, 63);
}

// 一列反复起止圆点：两根圆点列相距 4px（左右各一列）。
void draw_repeat_dots(detail::Gray& gray, int x) {
    draw_dot_column(gray, x);
    draw_dot_column(gray, x + 4);
}

detail::SystemCore make_staff_system() {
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

bool has_hit(const detail::StructureMarks& marks, int box, skeleton::BarlineKind kind,
             bool left_edge) {
    for (const detail::BarlineHit& hit : marks.barlines) {
        if (hit.box == box && hit.kind == kind && hit.left_edge == left_edge) {
            return true;
        }
    }
    return false;
}

// 把右缘序列换成最小分格（x 起点 20、相邻格共享边界）再跑 detect_barlines。
detail::StructureMarks detect_bars(detail::Gray& gray, const detail::SystemCore& system,
                                   std::initializer_list<int> right_edges,
                                   const skeleton::SkeletonThresholds& thresholds) {
    std::vector<common::Rect> boxes;
    int x = 20;
    for (const int x1 : right_edges) {
        boxes.push_back(common::Rect{x, 30, x1 - x, 100});
        x = x1;
    }
    detail::StructureMarks marks;
    detail::detect_barlines(gray, system, boxes, kCut, thresholds, marks);
    return marks;
}

} // namespace

TEST_CASE("skeleton marks: detect_barlines 直接/双线/终止线与反复起点边界归属",
          "[skeleton][marks]") {
    const detail::SystemCore system = make_staff_system();
    const skeleton::SkeletonThresholds thresholds;
    const auto full_bar = [](detail::Gray& gray, int x, int width) {
        draw_bar(gray, x, width, 40, 81);
    };

    SECTION("单线 / 双线（两根细线）/ 终止线（含粗线）") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 109, 3); // box0 右缘 110
        full_bar(gray, 196, 2); // box1 右缘 200：两根细线
        full_bar(gray, 200, 3);
        full_bar(gray, 275, 2); // box2 右缘 280：一根细线 + 一根粗线（4px >= 3.5）
        full_bar(gray, 279, 4);
        const detail::StructureMarks marks = detect_bars(gray, system, {110, 200, 280}, thresholds);
        REQUIRE(marks.barlines.size() == 3);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kSingle, false));
        CHECK(has_hit(marks, 1, skeleton::BarlineKind::kDouble, false));
        CHECK(has_hit(marks, 2, skeleton::BarlineKind::kFinal, false));
        CHECK(marks.warnings.empty());
    }

    SECTION("分格边界上的 |: 记右侧格左缘，不与普通右缘槽冲突") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 109, 3);
        draw_repeat_dots(gray, 115);
        const detail::StructureMarks marks = detect_bars(gray, system, {110, 200}, thresholds);
        REQUIRE(marks.barlines.size() == 1);
        CHECK(has_hit(marks, 1, skeleton::BarlineKind::kRepeatStart, true));
        CHECK(marks.warnings.empty());
    }

    SECTION("系统首内部 |: 不在分格边界：归所在格左缘") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 93, 2); // 细线
        full_bar(gray, 97, 4); // 粗线（|: 的 barline 结构证据）
        draw_repeat_dots(gray, 104);
        const detail::StructureMarks marks = detect_bars(gray, system, {110}, thresholds);
        REQUIRE(marks.barlines.size() == 1);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kRepeatStart, true));
        CHECK(marks.warnings.empty());
    }

    SECTION("系统末边界上的 |: 只 warning，不硬塞") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 109, 3);
        draw_repeat_dots(gray, 115);
        const detail::StructureMarks marks = detect_bars(gray, system, {110}, thresholds);
        CHECK(marks.barlines.empty());
        REQUIRE(marks.warnings.size() == 1);
        CHECK(marks.warnings[0].code == "repeat_start_at_system_end");
        CHECK(marks.warnings[0].message ==
              "repeat start barline at system end; owning measure is on the next system");
        REQUIRE(marks.warnings[0].where.has_value());
        CHECK(marks.warnings[0].where->x == 109);
        CHECK(marks.warnings[0].where->y == 40);
        CHECK(marks.warnings[0].where->width == 3);
        CHECK(marks.warnings[0].where->height == 41);
    }

    SECTION(":| 报终止格右缘、:|: 报两侧") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 109, 3);
        draw_repeat_dots(gray, 99);
        full_bar(gray, 199, 3);
        draw_repeat_dots(gray, 189);
        draw_repeat_dots(gray, 204);
        const detail::StructureMarks marks = detect_bars(gray, system, {110, 200}, thresholds);
        REQUIRE(marks.barlines.size() == 2);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kRepeatEnd, false));
        CHECK(has_hit(marks, 1, skeleton::BarlineKind::kRepeatBoth, false));
        CHECK(marks.warnings.empty());
    }

    SECTION("非边界孤立竖线无圆点证据是装饰，忽略") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 60, 3);
        const detail::StructureMarks marks = detect_bars(gray, system, {110}, thresholds);
        CHECK(marks.barlines.empty());
        CHECK(marks.warnings.empty());
    }
}
