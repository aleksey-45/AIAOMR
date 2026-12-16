// B2：split 与 marks 共用的 barline/反复圆点证据（internal/barline_evidence）契约回归。
// 小型合成页只锁定扫描参数、聚簇边界、圆点窗口/行基准与 detect_barlines 的边界归属；
// 默认阈值/判定不变，split 与 marks 的既有差异通过显式参数保持。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../measure_split_internal.hpp"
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

} // namespace

TEST_CASE("skeleton barline 证据: 竖线扫描按显式参数覆盖/深墨/细线/列间隙", "[skeleton][barline]") {
    const int y0 = 20;
    const int y1 = 70; // 高 50：45 行暗 = 恰好 0.90。
    const auto spec = [&](double coverage, bool inclusive, double core, int thin, int gap) {
        return detail::BarScanSpec{.x0 = 0,
                                   .x1 = 300,
                                   .y0 = y0,
                                   .y1 = y1,
                                   .cut = kCut,
                                   .coverage = coverage,
                                   .coverage_inclusive = inclusive,
                                   .core_ratio = core,
                                   .column_gap = gap,
                                   .thin_filter_min_width = thin};
    };

    SECTION("split 单 staff：严格覆盖、深墨比例、有宽线时滤细线") {
        detail::Gray gray = test_support::blank_page(300, 120, 255);
        draw_bar(gray, 30, 3, y0, y1);       // 宽 3、满覆盖、重墨
        draw_bar(gray, 80, 2, y0, y1);       // 宽 2、重墨（被细线过滤）
        draw_bar(gray, 120, 3, y0, y1, 100); // 暗但非深墨（100 >= 128*0.55）
        draw_bar(gray, 160, 3, y0, y0 + 45); // 覆盖恰为 0.90（严格 > 被拒）
        draw_bar(gray, 200, 2, y0, y1);      // 细线
        draw_bar(gray, 220, 3, y0, y1);      // 宽 3、重墨
        const auto runs = detail::scan_bar_runs(gray, spec(0.90, false, 0.55, 3, 1));
        REQUIRE(runs.size() == 2);
        CHECK(runs[0].first == 30);
        CHECK(runs[0].last == 32);
        CHECK(runs[0].width() == 3);
        CHECK(runs[1].first == 220);
        CHECK(runs[1].last == 222);
    }

    SECTION("覆盖阈值边界：split 严格 >0.90 拒、marks >=0.85 收") {
        detail::Gray gray = test_support::blank_page(300, 120, 255);
        draw_bar(gray, 160, 3, y0, y0 + 45); // 45/50 = 0.90
        CHECK(detail::scan_bar_runs(gray, spec(0.90, false, 0.0, 0, 1)).empty());
        const auto inclusive = detail::scan_bar_runs(gray, spec(0.85, true, 0.0, 0, 1));
        REQUIRE(inclusive.size() == 1);
        CHECK(inclusive[0].first == 160);
        CHECK(inclusive[0].last == 162);
    }

    SECTION("细线过滤：整带都细时保留；出现宽线后才滤掉细线") {
        detail::Gray gray = test_support::blank_page(300, 120, 255);
        draw_bar(gray, 40, 2, y0, y1);
        draw_bar(gray, 80, 1, y0, y1);
        REQUIRE(detail::scan_bar_runs(gray, spec(0.90, false, 0.0, 3, 1)).size() == 2);
        draw_bar(gray, 160, 3, y0, y1);
        const auto filtered = detail::scan_bar_runs(gray, spec(0.90, false, 0.0, 3, 1));
        REQUIRE(filtered.size() == 1);
        CHECK(filtered[0].first == 160);
        CHECK(filtered[0].last == 162);
    }

    SECTION("列间隙：split 只并相邻列，marks 把隔 1 列竖线并入同一 stroke") {
        detail::Gray gray = test_support::blank_page(300, 120, 255);
        for (const int x : {40, 42, 45}) {
            draw_bar(gray, x, 1, y0, y1);
        }
        for (const int x : {60, 61, 62}) {
            draw_bar(gray, x, 1, y0, y1);
        }
        const auto split = detail::scan_bar_runs(gray, spec(0.90, false, 0.0, 0, 1));
        REQUIRE(split.size() == 4);
        CHECK(split[0].first == 40);
        CHECK(split[0].last == 40);
        CHECK(split[1].first == 42);
        CHECK(split[2].first == 45);
        CHECK(split[3].first == 60);
        CHECK(split[3].last == 62);
        const auto marks = detail::scan_bar_runs(gray, spec(0.85, true, 0.0, 0, 2));
        REQUIRE(marks.size() == 3);
        CHECK(marks[0].first == 40);
        CHECK(marks[0].last == 42); // 中间空列被 stroke 跨度包住
        CHECK(marks[1].first == 45);
        CHECK(marks[1].last == 45);
        CHECK(marks[2].first == 60);
        CHECK(marks[2].last == 62);
    }
}

TEST_CASE("skeleton barline 证据: 聚簇间距边界与中心口径", "[skeleton][barline]") {
    const std::vector<detail::Run> runs{{20, 22}, {23, 24}, {30, 32}, {40, 42}};
    SECTION("split 圆整 gap=1：只并接触的 run") {
        const auto clusters = detail::cluster_bar_runs(runs, 1.0);
        REQUIRE(clusters.size() == 3);
        CHECK(clusters[0].first() == 20);
        CHECK(clusters[0].last() == 24);
        CHECK(clusters[0].center() == 22);
        CHECK(clusters[0].center_x() == 22.0);
        CHECK(clusters[1].first() == 30);
        CHECK(clusters[2].first() == 40);
    }
    SECTION("簇间距恰在边界：<= gap 合并，超过即分开") {
        const std::vector<detail::Run> pair{{20, 22}, {30, 32}}; // 30-22=8
        CHECK(detail::cluster_bar_runs(pair, 7.99).size() == 2);
        CHECK(detail::cluster_bar_runs(pair, 8.0).size() == 1);
    }
    SECTION("marks gap=repeat_gap_deg*deg：按 deg 放大合并多根竖线") {
        const auto clusters = detail::cluster_bar_runs(runs, 2.0 * 10.0);
        REQUIRE(clusters.size() == 1);
        CHECK(clusters[0].first() == 20);
        CHECK(clusters[0].last() == 42);
        CHECK(clusters[0].center_x() == 31.0);
        CHECK(clusters[0].center() == 31);
    }
}

TEST_CASE("skeleton barline 证据: 反复圆点计数含尺寸/行/窗口/口径边界", "[skeleton][barline]") {
    const skeleton::SkeletonThresholds thresholds;
    SECTION("上下两行各两个圆点；窗口大小与宽度边界") {
        detail::Gray gray = test_support::blank_page(240, 130, 255);
        draw_dot_column(gray, 60);
        draw_dot_column(gray, 68);
        const int all = detail::count_repeat_dots(gray, kCut, 40.0, 80.0,
                                                  detail::RepeatDotRowFrame::kPageStaffTop, 50, 90,
                                                  10.0, thresholds);
        CHECK(all == 4);
        const int one_column = detail::count_repeat_dots(gray, kCut, 40.0, 80.0,
                                                         detail::RepeatDotRowFrame::kPageStaffTop,
                                                         50, 66, 10.0, thresholds);
        CHECK(one_column == 2);
        CHECK(detail::count_repeat_dots(gray, kCut, 40.0, 80.0,
                                        detail::RepeatDotRowFrame::kPageStaffTop, 50, 51, 10.0,
                                        thresholds) == 0);
    }
    SECTION("过大/过小/偏行圆点被过滤") {
        detail::Gray gray = test_support::blank_page(240, 130, 255);
        draw_dot_column(gray, 40);
        draw_dot_column(gray, 48);
        draw_dot(gray, 60, 52, 9);           // 长边 9 > 0.8*10=8
        test_support::plot(gray, 80, 55, 0); // 面积 1 < lround(0.015*100)=2
        draw_dot(gray, 90, 40);              // 中心 y=42，离线行 55/65 超 4px 容差
        const int dots = detail::count_repeat_dots(gray, kCut, 40.0, 80.0,
                                                   detail::RepeatDotRowFrame::kPageStaffTop, 30,
                                                   110, 10.0, thresholds);
        CHECK(dots == 4);
    }
    SECTION("split 相对圆整带顶 vs marks 页面 staff_top：0.5px 行基准差异") {
        detail::Gray gray = test_support::blank_page(200, 130, 255);
        draw_dot(gray, 60, 58); // 中心 y=60：split 行 56 差 4（含边界），marks 行 55.5 差 4.5
        draw_dot(gray, 60, 63); // 中心 y=65：两套口径都在容差内
        const int split = detail::count_repeat_dots(gray, kCut, 40.5, 80.0,
                                                    detail::RepeatDotRowFrame::kRelativeToBand, 50,
                                                    80, 10.0, thresholds);
        const int marks = detail::count_repeat_dots(gray, kCut, 40.5, 80.0,
                                                    detail::RepeatDotRowFrame::kPageStaffTop, 50,
                                                    80, 10.0, thresholds);
        CHECK(split == 2);
        CHECK(marks == 1);
    }
}

TEST_CASE("skeleton 切分: 反复圆点证据判左右（|: / :| / :|:）", "[skeleton][split]") {
    const detail::SystemCore system = make_staff_system();
    const skeleton::SkeletonThresholds thresholds;
    detail::Cluster cluster;
    cluster.runs.push_back({110, 112});
    auto page = [&](bool left_dots, bool right_dots) {
        detail::Gray gray = test_support::blank_page(300, 140, 255);
        if (left_dots) {
            draw_dot_column(gray, 100);
            draw_dot_column(gray, 105);
        }
        if (right_dots) {
            draw_dot_column(gray, 116);
            draw_dot_column(gray, 121);
        }
        return gray;
    };
    CHECK(detail::repeat_side(page(false, false), kCut, system, cluster, 10.0, thresholds) ==
          detail::RepeatSide::kNone);
    CHECK(detail::repeat_side(page(true, false), kCut, system, cluster, 10.0, thresholds) ==
          detail::RepeatSide::kLeft);
    CHECK(detail::repeat_side(page(false, true), kCut, system, cluster, 10.0, thresholds) ==
          detail::RepeatSide::kRight);
    CHECK(detail::repeat_side(page(true, true), kCut, system, cluster, 10.0, thresholds) ==
          detail::RepeatSide::kBoth);
}

TEST_CASE("skeleton marks: detect_barlines 直接/双线/终止线与反复起点边界归属",
          "[skeleton][marks]") {
    const detail::SystemCore system = make_staff_system();
    const skeleton::SkeletonThresholds thresholds;
    const auto full_bar = [](detail::Gray& gray, int x, int width) {
        draw_bar(gray, x, width, 40, 81);
    };
    const auto boxes = [](std::initializer_list<int> right_edges) {
        std::vector<common::Rect> result;
        int x = 20;
        for (const int x1 : right_edges) {
            result.push_back(common::Rect{x, 30, x1 - x, 100});
            x = x1;
        }
        return result;
    };

    SECTION("单线 / 双线（两根细线）/ 终止线（含粗线）") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 109, 3); // box0 右缘 110
        full_bar(gray, 196, 2); // box1 右缘 200：两根细线
        full_bar(gray, 200, 3);
        full_bar(gray, 275, 2); // box2 右缘 280：一根细线 + 一根粗线（4px >= 3.5）
        full_bar(gray, 279, 4);
        detail::StructureMarks marks;
        detail::detect_barlines(gray, system, boxes({110, 200, 280}), kCut, thresholds, marks);
        REQUIRE(marks.barlines.size() == 3);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kSingle, false));
        CHECK(has_hit(marks, 1, skeleton::BarlineKind::kDouble, false));
        CHECK(has_hit(marks, 2, skeleton::BarlineKind::kFinal, false));
        CHECK(marks.warnings.empty());
    }

    SECTION("分格边界上的 |: 记右侧格左缘，不与普通右缘槽冲突") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 109, 3);
        draw_dot_column(gray, 115);
        draw_dot_column(gray, 119);
        detail::StructureMarks marks;
        detail::detect_barlines(gray, system, boxes({110, 200}), kCut, thresholds, marks);
        REQUIRE(marks.barlines.size() == 1);
        CHECK(has_hit(marks, 1, skeleton::BarlineKind::kRepeatStart, true));
        CHECK(marks.warnings.empty());
    }

    SECTION("系统首内部 |: 不在分格边界：归所在格左缘") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 95, 3);
        draw_dot_column(gray, 100);
        draw_dot_column(gray, 104);
        detail::StructureMarks marks;
        detail::detect_barlines(gray, system, boxes({110}), kCut, thresholds, marks);
        REQUIRE(marks.barlines.size() == 1);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kRepeatStart, true));
        CHECK(marks.warnings.empty());
    }

    SECTION("系统末边界上的 |: 只 warning，不硬塞") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 109, 3);
        draw_dot_column(gray, 115);
        draw_dot_column(gray, 119);
        detail::StructureMarks marks;
        detail::detect_barlines(gray, system, boxes({110}), kCut, thresholds, marks);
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
        draw_dot_column(gray, 99);
        draw_dot_column(gray, 103);
        full_bar(gray, 199, 3);
        draw_dot_column(gray, 189);
        draw_dot_column(gray, 193);
        draw_dot_column(gray, 204);
        draw_dot_column(gray, 208);
        detail::StructureMarks marks;
        detail::detect_barlines(gray, system, boxes({110, 200}), kCut, thresholds, marks);
        REQUIRE(marks.barlines.size() == 2);
        CHECK(has_hit(marks, 0, skeleton::BarlineKind::kRepeatEnd, false));
        CHECK(has_hit(marks, 1, skeleton::BarlineKind::kRepeatBoth, false));
        CHECK(marks.warnings.empty());
    }

    SECTION("非边界孤立竖线无圆点证据是装饰，忽略") {
        detail::Gray gray = test_support::blank_page(320, 160, 255);
        full_bar(gray, 60, 3);
        detail::StructureMarks marks;
        detail::detect_barlines(gray, system, boxes({110}), kCut, thresholds, marks);
        CHECK(marks.barlines.empty());
        CHECK(marks.warnings.empty());
    }
}
