// 加线锚定裁切：谱线外的高音（ledger line）必须把裁片向上扩到位；厚横条不误当加线。
#include "catch_amalgamated.hpp"

#include <vector>

#include "../../internal/image.hpp"
#include "../../internal/system_detect.hpp"
#include "../support.hpp"

namespace detail = aiaomr::skeleton::detail;
namespace test_support = aiaomr::skeleton::test_support;
using aiaomr::common::Rect;
using aiaomr::skeleton::RowKind;

namespace {

detail::SystemCore staff_system() {
    detail::SystemCore system;
    system.deg = 20.0f;
    system.staff_lines = {100.0f, 120.0f, 140.0f, 160.0f, 180.0f};
    aiaomr::skeleton::SystemRow staff;
    staff.kind = RowKind::kStaff;
    staff.lines = system.staff_lines;
    system.rows.push_back(staff);
    return system;
}

void draw_staff(detail::Gray& gray) {
    for (int y = 100; y <= 180; y += 20) {
        for (int x = 20; x < 180; ++x) {
            test_support::plot(gray, x, y, 0);
        }
    }
}

void draw_bar(detail::Gray& gray, int y, int thickness) {
    for (int row = y; row < y + thickness; ++row) {
        for (int x = 60; x < 100; ++x) {
            test_support::plot(gray, x, row, 0);
        }
    }
}

} // namespace

TEST_CASE("crop ledger: 谱线外加线把裁片顶扩到高音上方") {
    detail::Gray gray = test_support::blank_page(200, 240, 255);
    draw_staff(gray);
    draw_bar(gray, 60, 2); // ledger line：2px 厚、2deg 宽
    // 加线上方的符头墨迹（不应被当成加线）。
    for (int y = 44; y < 57; ++y) {
        for (int x = 74; x < 86; ++x) {
            test_support::plot(gray, x, y, 0);
        }
    }
    const detail::SystemCore system = staff_system();
    const Rect box{20, 90, 160, 100};
    const Rect expanded = detail::expand_box_to_ledger(gray, box, system, 128.0, 0, 240);
    // ledger y=60，pad=1deg=20px -> 顶边 40，覆盖符头（44..56）。
    CHECK(expanded.y <= 40);
    CHECK(expanded.y1() >= box.y1());
}

TEST_CASE("crop ledger: 厚横条/符头不被当成加线") {
    detail::Gray gray = test_support::blank_page(200, 240, 255);
    draw_staff(gray);
    draw_bar(gray, 60, 8); // 8px 厚：超过 0.20deg=4px 上限
    const detail::SystemCore system = staff_system();
    const Rect box{20, 90, 160, 100};
    const Rect expanded = detail::expand_box_to_ledger(gray, box, system, 128.0, 0, 240);
    CHECK(expanded.y == box.y);
    CHECK(expanded.y1() == box.y1());
}

TEST_CASE("crop ledger: 加线越过相邻系统边界时不扩") {
    detail::Gray gray = test_support::blank_page(200, 240, 255);
    draw_staff(gray);
    draw_bar(gray, 60, 2);
    const detail::SystemCore system = staff_system();
    const Rect box{20, 90, 160, 100};
    // 邻居边界 y_min=70 -> top_floor=80，加线(60)在边界外。
    const Rect expanded = detail::expand_box_to_ledger(gray, box, system, 128.0, 70, 240);
    CHECK(expanded.y == box.y);
}