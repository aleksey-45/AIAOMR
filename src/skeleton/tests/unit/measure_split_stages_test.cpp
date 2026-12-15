// P2-8：measure_split 大函数拆为分阶段 helper 后的契约回归。
// 小型合成页只用于锁定几何/阈值分支：staff 带竖线与 core 墨判据、多 staff 整组带、
// TAB 带信任与选带顺序、右缘补线、尾格伪格证据及 find_measure_boxes 的 warning/兜底顺序。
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

constexpr int kPageW = 300;
constexpr int kPageH = 180;
constexpr double kCut = 128.0;

void draw_bar(detail::Gray& gray, int x, int width, int y0, int y1, uint8_t ink = 0) {
    for (int xx = x; xx < x + width; ++xx) {
        for (int y = y0; y < y1; ++y) {
            test_support::plot(gray, xx, y, ink);
        }
    }
}

detail::SystemCore make_staff_only_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 170;
    system.deg = 10.0f;
    system.staff_lines = {40.0f, 50.0f, 60.0f, 70.0f, 80.0f};
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.lines = system.staff_lines;
    system.rows.push_back(row);
    return system;
}

detail::SystemCore make_two_staff_system() {
    detail::SystemCore system = make_staff_only_system();
    skeleton::SystemRow second;
    second.kind = skeleton::RowKind::kStaff;
    second.lines = {120.0f, 130.0f, 140.0f, 150.0f, 160.0f};
    system.rows.push_back(second);
    system.staff_lines = second.lines;
    return system;
}

bool is_rect(const common::Rect& rect, int x, int y, int width, int height) {
    return rect.x == x && rect.y == y && rect.width == width && rect.height == height;
}

bool has_warning(const std::vector<skeleton::SkeletonWarning>& warnings, const std::string& code,
                 const std::string& message) {
    for (const skeleton::SkeletonWarning& warning : warnings) {
        if (warning.code == code && warning.message == message) {
            return true;
        }
    }
    return false;
}

bool has_run(const std::vector<detail::Run>& runs, int first, int last) {
    for (const detail::Run& run : runs) {
        if (run.first == first && run.last == last) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("skeleton 切分 helper: 单 staff 四竖线切三格且框坐标稳定", "[skeleton][split]") {
    detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
    for (const int x : {20, 110, 200, 280}) {
        draw_bar(gray, x, 3, 38, 83);
    }
    const detail::SystemCore system = make_staff_only_system();
    const common::Rect content{0, 0, kPageW, kPageH};
    std::vector<skeleton::SkeletonWarning> warnings;
    const auto boxes = detail::find_measure_boxes(gray, system, content, kCut, warnings,
                                                  skeleton::SkeletonThresholds{});
    CHECK(warnings.empty());
    REQUIRE(boxes.size() == 3);
    CHECK(is_rect(boxes[0], 21, 20, 90, 150));
    CHECK(is_rect(boxes[1], 111, 20, 90, 150));
    CHECK(is_rect(boxes[2], 201, 20, 80, 150));
}

TEST_CASE("skeleton 切分 helper: 入口守卫与不足两竖线的 warning/兜底", "[skeleton][split]") {
    const detail::SystemCore system = make_staff_only_system();
    const skeleton::SkeletonThresholds thresholds;
    const common::Rect content{0, 0, kPageW, kPageH};

    SECTION("空灰度页直接返回空框且不告警") {
        detail::Gray empty;
        std::vector<skeleton::SkeletonWarning> warnings;
        CHECK(
            detail::find_measure_boxes(empty, system, content, kCut, warnings, thresholds).empty());
        CHECK(warnings.empty());
    }
    SECTION("TAB-only（无 staff_lines）由上层记根因 warning，此处不猜") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        detail::SystemCore tab_only = system;
        tab_only.staff_lines.clear();
        std::vector<skeleton::SkeletonWarning> warnings;
        CHECK(detail::find_measure_boxes(gray, tab_only, content, kCut, warnings, thresholds)
                  .empty());
        CHECK(warnings.empty());
    }
    SECTION("内容带过窄：content band too small") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = detail::find_measure_boxes(gray, system, common::Rect{10, 0, 2, kPageH},
                                                      kCut, warnings, thresholds);
        CHECK(boxes.empty());
        REQUIRE(warnings.size() == 1);
        CHECK(has_warning(warnings, "no_barlines", "content band too small"));
    }
    SECTION("只有一条竖线：fewer than two consistent barlines + 整带兜底框") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        draw_bar(gray, 100, 3, 38, 83);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            detail::find_measure_boxes(gray, system, content, kCut, warnings, thresholds);
        REQUIRE(boxes.size() == 1);
        CHECK(is_rect(boxes[0], 0, 20, kPageW, 150));
        REQUIRE(warnings.size() == 1);
        CHECK(has_warning(warnings, "no_barlines", "fewer than two consistent barlines"));
    }
}

TEST_CASE("skeleton 切分 helper: 伪尾格只丢空白+整页边框线，真窄尾格保留", "[skeleton][split]") {
    const detail::SystemCore system = make_staff_only_system();
    const skeleton::SkeletonThresholds thresholds;
    const common::Rect content{0, 0, kPageW, kPageH};
    auto make_page = []() {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        draw_bar(gray, 20, 3, 38, 83);
        draw_bar(gray, 110, 3, 38, 83);
        return gray;
    };

    SECTION("空白尾格 + 右边界竖线贯穿整页 → 丢伪尾格") {
        detail::Gray gray = make_page();
        draw_bar(gray, 280, 3, 0, kPageH);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            detail::find_measure_boxes(gray, system, content, kCut, warnings, thresholds);
        REQUIRE(boxes.size() == 1);
        CHECK(is_rect(boxes[0], 21, 20, 90, 150));
        CHECK(warnings.empty());
    }
    SECTION("空白尾格 + 普通谱带内小节线 → 保留尾格") {
        detail::Gray gray = make_page();
        draw_bar(gray, 280, 3, 38, 83);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            detail::find_measure_boxes(gray, system, content, kCut, warnings, thresholds);
        REQUIRE(boxes.size() == 2);
        CHECK(is_rect(boxes[0], 21, 20, 90, 150));
        CHECK(is_rect(boxes[1], 111, 20, 170, 150));
    }
    SECTION("尾格内有内容墨迹 + 整页边框线 → 宁可不丢") {
        detail::Gray gray = make_page();
        draw_bar(gray, 280, 3, 0, kPageH);
        test_support::plot(gray, 200, 45, 0);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            detail::find_measure_boxes(gray, system, content, kCut, warnings, thresholds);
        REQUIRE(boxes.size() == 2);
        CHECK(is_rect(boxes[1], 111, 20, 170, 150));
    }
}

TEST_CASE("skeleton 切分 helper: 完整 TAB 带优先，不完整 TAB 带回退五线带", "[skeleton][split]") {
    const skeleton::SkeletonThresholds thresholds;
    const common::Rect content{0, 0, kPageW, kPageH};
    auto make_mixed = [](const std::vector<float>& tab_lines) {
        detail::SystemCore system = make_staff_only_system();
        skeleton::SystemRow tab;
        tab.kind = skeleton::RowKind::kTab;
        tab.lines = tab_lines;
        system.tab_lines = tab_lines;
        system.rows.push_back(tab);
        return system;
    };

    SECTION("TAB 带可信且有内部竖线：优先 TAB 带（staff 少一条竖线）") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        for (const int x : {20, 110, 280}) {
            draw_bar(gray, x, 3, 38, 83); // staff 带缺 x=200 竖线
        }
        for (const int x : {20, 110, 200, 280}) {
            draw_bar(gray, x, 3, 98, 148); // TAB 带高 50px >= 2.5deg
        }
        detail::SystemCore system = make_mixed({100.0f, 115.0f, 130.0f, 145.0f});
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            detail::find_measure_boxes(gray, system, content, kCut, warnings, thresholds);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 3);
        CHECK(is_rect(boxes[0], 21, 20, 90, 150));
        CHECK(is_rect(boxes[1], 111, 20, 90, 150));
        CHECK(is_rect(boxes[2], 201, 20, 80, 150));
    }
    SECTION("TAB 带高度不足（拼接缝窄带）：trusted=false，回退 staff 带") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        for (const int x : {20, 110, 280}) {
            draw_bar(gray, x, 3, 38, 83);
        }
        // tab_lines 间距 6px：tab_top=98、tab_bottom=121 → 23px < round(2.5*10)=25px。
        for (const int x : {20, 110, 200, 280}) {
            draw_bar(gray, x, 3, 98, 121);
        }
        detail::SystemCore system = make_mixed({100.0f, 106.0f, 112.0f, 118.0f});
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes =
            detail::find_measure_boxes(gray, system, content, kCut, warnings, thresholds);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 2);
        CHECK(is_rect(boxes[0], 21, 20, 90, 150));
        CHECK(is_rect(boxes[1], 111, 20, 170, 150));
    }
}

TEST_CASE("skeleton 切分 helper: 右缘补线只取另一带贴右缘且净距足够的竖线", "[skeleton][split]") {
    const skeleton::SkeletonThresholds thresholds;
    const int x1 = 300;
    const double deg = 10.0;

    SECTION("补入唯一合格线并保持按 x 排序") {
        std::vector<detail::Run> runs{{20, 22}, {100, 102}, {150, 152}};
        const std::vector<detail::Run> other{{40, 42}, {270, 272}, {280, 282}};
        detail::split_extend_runs_to_right_edge(runs, other, x1, deg, thresholds);
        REQUIRE(runs.size() == 4);
        CHECK(has_run(runs, 20, 22));
        CHECK(has_run(runs, 100, 102));
        CHECK(has_run(runs, 150, 152));
        CHECK(has_run(runs, 270, 272));
        CHECK_FALSE(has_run(runs, 280, 282));
    }
    SECTION("所选带已贴近右缘（未超过 edge_gap）不补") {
        std::vector<detail::Run> runs{{20, 22}, {260, 262}};
        const std::vector<detail::Run> other{{280, 282}};
        detail::split_extend_runs_to_right_edge(runs, other, x1, deg, thresholds);
        REQUIRE(runs.size() == 2);
        CHECK_FALSE(has_run(runs, 280, 282));
    }
    SECTION("另一带竖线不贴右缘（x<=x1-edge_take）不补") {
        std::vector<detail::Run> runs{{20, 22}, {100, 102}};
        const std::vector<detail::Run> other{{265, 267}};
        detail::split_extend_runs_to_right_edge(runs, other, x1, deg, thresholds);
        REQUIRE(runs.size() == 2);
        CHECK_FALSE(has_run(runs, 265, 267));
    }
    SECTION("与已选末线净距不足（x<=last+edge_clear）不补") {
        std::vector<detail::Run> runs{{20, 22}, {246, 248}};
        const std::vector<detail::Run> other{{266, 268}};
        detail::split_extend_runs_to_right_edge(runs, other, x1, deg, thresholds);
        REQUIRE(runs.size() == 2);
        CHECK_FALSE(has_run(runs, 266, 268));
    }
    SECTION("少于两条竖线不补") {
        std::vector<detail::Run> runs{{100, 102}};
        const std::vector<detail::Run> other{{280, 282}};
        detail::split_extend_runs_to_right_edge(runs, other, x1, deg, thresholds);
        REQUIRE(runs.size() == 1);
        CHECK_FALSE(has_run(runs, 280, 282));
    }
}

TEST_CASE("skeleton 切分 helper: staff 带只认重墨竖线并滤细线，多 staff 用整组带",
          "[skeleton][split]") {
    const skeleton::SkeletonThresholds thresholds;

    SECTION("单 staff：浅灰竖线不满足 core 比例被拒，细线在有宽线时被滤") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        draw_bar(gray, 100, 3, 38, 83, 100); // 暗但非深墨：100 >= 128*0.55
        draw_bar(gray, 160, 3, 38, 83, 0);   // 重墨宽 3px
        draw_bar(gray, 240, 2, 38, 83, 0);   // 重墨但宽 2px < 3
        const detail::SystemCore system = make_staff_only_system();
        const auto runs = detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds);
        REQUIRE(runs.size() == 1);
        CHECK(runs[0].first == 160);
        CHECK(runs[0].last == 162);
    }
    SECTION("多 staff：整组带贯通线保留，1px 细线被滤") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        const detail::SystemCore system = make_two_staff_system();
        // staff_top=38、staff_bottom=round(160)+3=163。
        draw_bar(gray, 100, 2, 38, 163, 0);
        draw_bar(gray, 200, 1, 38, 163, 0);
        const auto runs = detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds);
        REQUIRE(runs.size() == 1);
        CHECK(runs[0].first == 100);
        CHECK(runs[0].last == 101);
    }
    SECTION("多 staff：无内部贯通线时走逐行交集，整组边缘线保留") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        const detail::SystemCore system = make_two_staff_system();
        draw_bar(gray, 0, 2, 38, 163, 0); // 边缘线不参与 interior_count
        const auto runs = detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds);
        REQUIRE(runs.size() == 1);
        CHECK(runs[0].first == 0);
        CHECK(runs[0].last == 1);
    }
}

TEST_CASE(
    "skeleton 切分 helper: 选带分支顺序（可信 TAB > staff 内部线 > TAB 两条 > staff 两条 > 空）",
    "[skeleton][split]") {
    const skeleton::SkeletonThresholds thresholds;
    const std::vector<detail::Run> interior{{100, 102}, {200, 202}};
    const std::vector<detail::Run> boundary{{0, 2}, {296, 299}};
    bool using_tab = false;

    SECTION("可信 TAB 且内部有小节线：选 TAB") {
        const auto runs = detail::split_select_bar_runs(interior, interior, true, 0, kPageW, 10.0,
                                                        thresholds, using_tab);
        CHECK(using_tab);
        CHECK(runs.size() == 2);
        CHECK(has_run(runs, 100, 102));
    }
    SECTION("TAB 带不可信：即使 TAB 有内部线也先选 staff 内部线") {
        const auto runs = detail::split_select_bar_runs(interior, interior, false, 0, kPageW, 10.0,
                                                        thresholds, using_tab);
        CHECK_FALSE(using_tab);
        CHECK(runs.size() == 2);
    }
    SECTION("可信 TAB 但无内部线：回退 staff 内部线") {
        const auto runs = detail::split_select_bar_runs(interior, boundary, true, 0, kPageW, 10.0,
                                                        thresholds, using_tab);
        CHECK_FALSE(using_tab);
        CHECK(runs.size() == 2);
        CHECK(has_run(runs, 100, 102));
    }
    SECTION("两带都只有边缘线：TAB 两条优先（沿用原分支顺序）") {
        const auto runs = detail::split_select_bar_runs(boundary, boundary, false, 0, kPageW, 10.0,
                                                        thresholds, using_tab);
        CHECK(using_tab);
        CHECK(runs.size() == 2);
    }
    SECTION("TAB 只有一条边缘线、staff 两条：选 staff") {
        const std::vector<detail::Run> tab_one{{0, 2}};
        const auto runs = detail::split_select_bar_runs(boundary, tab_one, false, 0, kPageW, 10.0,
                                                        thresholds, using_tab);
        CHECK_FALSE(using_tab);
        CHECK(runs.size() == 2);
    }
    SECTION("两带都空：返回空且 using_tab=false") {
        const std::vector<detail::Run> none;
        const auto runs = detail::split_select_bar_runs(none, none, false, 0, kPageW, 10.0,
                                                        thresholds, using_tab);
        CHECK_FALSE(using_tab);
        CHECK(runs.empty());
    }
}
