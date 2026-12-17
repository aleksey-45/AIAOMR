// task-100：右缘末小节的竖线经 coverage/core 门后只剩 2px 宽时，会被 staff 带 thin 过滤
// （thin_filter_min_width=3）删掉；TAB 带又没有右端线时，split_extend_runs_to_right_edge 的
// other 带无候选，末格丢失（contrast-0.90×0.70、dpi-200×1.40 的 sys7/sys11，deg≈16–20）。
// 修复：被 thin 删除、但覆盖/core 已过的 ≥2px run 只保留为右缘补线候选（不参与普通选带/分格，
// 1px UI 细线不入候选、不当右缘锚）。合成页只锁几何/门分支；不新增阈值/px 常数/单元特判。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../measure_split_internal.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;

namespace {

constexpr int kPageW = 1500;
constexpr int kPageH = 300;
constexpr double kCut = 128.0;
constexpr float kDeg = 20.0f;
// 与 staff_lines {40,60,80,100,120} / tab_lines {160,190,220,250} 的带边界一致：
// staff_top=40-2=38、staff_bottom=120+3=123；tab_top=160-2=158、tab_bottom=250+3=253（高 95px）。
constexpr int kStaffTop = 38;
constexpr int kStaffBottom = 123;
constexpr int kTabTop = 158;
constexpr int kTabBottom = 253;
constexpr int kRightBarX = 1420;

void draw_bar(detail::Gray& gray, int x, int width, int y0, int y1, uint8_t ink = 0) {
    for (int xx = x; xx < x + width; ++xx) {
        for (int y = y0; y < y1; ++y) {
            test_support::plot(gray, xx, y, ink);
        }
    }
}

detail::SystemCore make_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 280;
    system.deg = kDeg;
    system.staff_lines = {40.0f, 60.0f, 80.0f, 100.0f, 120.0f};
    skeleton::SystemRow staff;
    staff.kind = skeleton::RowKind::kStaff;
    staff.lines = system.staff_lines;
    system.rows.push_back(staff);
    system.tab_lines = {160.0f, 190.0f, 220.0f, 250.0f};
    skeleton::SystemRow tab;
    tab.kind = skeleton::RowKind::kTab;
    tab.lines = system.tab_lines;
    system.rows.push_back(tab);
    return system;
}

// 两带都有 4 条 3px 内部/左缘小节线；右端小节线只画在 staff 带（TAB 带缺右端，同 V 视频帧）。
detail::Gray make_page(int staff_right_width, int staff_right_x = kRightBarX) {
    detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
    for (const int x : {100, 500, 900, 1300}) {
        draw_bar(gray, x, 3, kStaffTop, kStaffBottom);
        draw_bar(gray, x, 3, kTabTop, kTabBottom);
    }
    if (staff_right_width > 0) {
        draw_bar(gray, staff_right_x, staff_right_width, kStaffTop, kStaffBottom);
    }
    return gray;
}

bool has_run(const std::vector<detail::Run>& runs, int first, int last) {
    for (const detail::Run& run : runs) {
        if (run.first == first && run.last == last) {
            return true;
        }
    }
    return false;
}

std::vector<common::Rect> boxes_of(const detail::Gray& gray, const detail::SystemCore& system,
                                   std::vector<skeleton::SkeletonWarning>& warnings) {
    return detail::find_measure_boxes(gray, system, common::Rect{0, 0, kPageW, kPageH}, kCut,
                                      warnings, {});
}

} // namespace

TEST_CASE("skeleton 切分 helper: staff 2px 右末线被 thin 滤掉时仍作为右缘候选补回末格",
          "[skeleton][split][task-100]") {
    const detail::SystemCore system = make_system();
    const skeleton::SkeletonThresholds thresholds;

    SECTION("仅 staff 带画 2px 右末线、TAB 带缺右端：thin 候选带出 4 框且末格到 1421") {
        const detail::Gray gray = make_page(/*staff_right_width=*/2);

        // 普通 run 选择不变：2px 末线仍被 thin 门滤掉（不混进 staff_runs/内部线计数）。
        std::vector<detail::Run> thin;
        const auto staff_runs =
            detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds, &thin);
        REQUIRE(staff_runs.size() == 4);
        CHECK(has_run(staff_runs, 100, 102));
        CHECK(has_run(staff_runs, 1300, 1302));
        CHECK_FALSE(has_run(staff_runs, kRightBarX, kRightBarX + 1));
        REQUIRE(thin.size() == 1);
        CHECK(thin[0].first == kRightBarX);
        CHECK(thin[0].last == kRightBarX + 1);

        const auto tab = detail::split_tab_band_runs(gray, system, 0, kPageW, kCut, thresholds);
        REQUIRE(tab.trusted);
        CHECK(tab.runs.size() == 4);
        CHECK_FALSE(has_run(tab.runs, kRightBarX, kRightBarX + 1));

        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 4);
        CHECK(boxes[3].x == 1301);
        CHECK(boxes[3].x + boxes[3].width == 1421); // 2px 真末线中心 = round((1420+1421)/2)
    }

    SECTION("没有 staff 右末线（只有内部线）：不越界多切，保持 3 框到 1301") {
        const detail::Gray gray = make_page(/*staff_right_width=*/0);
        std::vector<detail::Run> thin;
        const auto staff_runs =
            detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds, &thin);
        CHECK(staff_runs.size() == 4);
        CHECK(thin.empty());
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 3);
        CHECK(boxes[2].x + boxes[2].width == 1301);
    }

    SECTION("对照：同页 staff 右末线为 3px 宽（未被 thin 删）：既有补线路径给出同样 4 框") {
        const detail::Gray gray = make_page(/*staff_right_width=*/3);
        std::vector<detail::Run> thin;
        const auto staff_runs =
            detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds, &thin);
        REQUIRE(staff_runs.size() == 5);
        CHECK(has_run(staff_runs, kRightBarX, kRightBarX + 2));
        CHECK(thin.empty());
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 4);
        CHECK(boxes[3].x == 1301);
        CHECK(boxes[3].x + boxes[3].width == 1421);
    }

    SECTION("staff 带中部孤立 2px 细线只入候选、不把右缘锚到它：仍 3 框到 1301") {
        detail::Gray gray = make_page(/*staff_right_width=*/0);
        draw_bar(gray, 700, 2, kStaffTop, kStaffBottom); // 中部细竖线（非右缘）
        std::vector<detail::Run> thin;
        const auto staff_runs =
            detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds, &thin);
        CHECK(staff_runs.size() == 4);
        REQUIRE(thin.size() == 1);
        CHECK(thin[0].first == 700);
        CHECK(thin[0].last == 701);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 3);
        CHECK(boxes[2].x + boxes[2].width == 1301);
    }
}

TEST_CASE("skeleton 切分 helper: 1px UI 竖线不进右缘候选、不补、也不当右缘锚",
          "[skeleton][split][task-100]") {
    const detail::SystemCore system = make_system();
    const skeleton::SkeletonThresholds thresholds;

    SECTION("右端只有 1px 竖线：不入候选，保持 3 框到 1301（不被当成右末小节线）") {
        const detail::Gray gray = make_page(/*staff_right_width=*/1);
        std::vector<detail::Run> thin;
        const auto staff_runs =
            detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds, &thin);
        REQUIRE(staff_runs.size() == 4);
        CHECK_FALSE(has_run(staff_runs, kRightBarX, kRightBarX));
        CHECK(thin.empty());
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 3);
        CHECK(boxes[2].x + boxes[2].width == 1301);
    }

    SECTION("更右的 1px UI 伪线（1460）不扩大右缘锚：仍 3 框到 1301") {
        const detail::Gray gray = make_page(/*staff_right_width=*/1, /*staff_right_x=*/1460);
        std::vector<detail::Run> thin;
        const auto staff_runs =
            detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds, &thin);
        REQUIRE(staff_runs.size() == 4);
        CHECK(thin.empty());
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 3);
        CHECK(boxes[2].x + boxes[2].width == 1301);
    }

    SECTION("2px 真末线 + 1px UI 伪线（更右）：只入 2px 候选并补到 1421，不推到 UI 的 1461") {
        detail::Gray gray = make_page(/*staff_right_width=*/2);
        draw_bar(gray, 1460, 1, kStaffTop, kStaffBottom);
        std::vector<detail::Run> thin;
        const auto staff_runs =
            detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds, &thin);
        CHECK(staff_runs.size() == 4);
        REQUIRE(thin.size() == 1);
        CHECK(thin[0].first == kRightBarX);
        CHECK(thin[0].last == kRightBarX + 1);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 4);
        CHECK(boxes[3].x == 1301);
        CHECK(boxes[3].x + boxes[3].width == 1421);
    }
}
