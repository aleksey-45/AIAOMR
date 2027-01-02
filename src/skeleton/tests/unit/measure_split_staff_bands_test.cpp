// task-10：多 staff 小节线检测对齐 staff+TAB 的分带拆分方法。
// - 每个 staff 行独立成带扫描（单 staff 规则：覆盖 0.90 + 深墨比 0.55 + thin 3px + 孤立/附着）；
// - 逐 band 得到 barlines 后按带证据合并：所有 band 同 x 都有竖线 → 接受；只有部分 band 有竖线
//   时仅接受既有小节线笔画宽度证据（barline stroke width）或系统边缘 run（某 band 横线断开/
//   被遮挡由其它 band 兜底）；单 band 的细碎孤立符干不因并集被带回；
// - 上下行对齐的和弦符干在各 band 由附着判据拒绝，不造假分界。
// 合成页只锁几何/带证据分支，不新增阈值/坐标特判。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <cstdio>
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

constexpr int kPageW = 1000;
constexpr int kPageH = 420;
constexpr double kCut = 128.0;
constexpr float kDeg = 30.0f;
// 两 staff：lines 40..160 / 260..380；split 带 = front.top-2 .. back.bottom+3。
constexpr int kRow0BandTop = 38;
constexpr int kRow0BandBottom = 163; // exclusive
constexpr int kRow1BandTop = 258;
constexpr int kRow1BandBottom = 383; // exclusive
// 真小节线（宽 6px = 0.20deg，落在既有 barline stroke width 0.15–0.21deg 内）。
constexpr int kBarWidth = 6;
// 首小节 20..203 = 183px（6.1deg）需宽于默认 min_measure_width_deg=5deg，才进入切分。
constexpr int kBarBoth = 200;
constexpr int kBarTopOnly = 400; // 仅上 band 有：下 band 缺线由其它 band 证据兜底
constexpr int kBarBroken = 700;  // 上 band 完整、下 band 只剩一小段（覆盖率不足）
constexpr int kBarEnd = 900;
// 上下行对齐的和弦符干（宽 3px，带附着符头 → 两 band 都应按附着判据拒绝）。
constexpr int kAlignedStemX = 545;
// 仅在上 band 出现、无附着的孤立细竖线（宽 3px，非 barline 宽度）→ 合并时不得成为分界。
constexpr int kLoneStemX = 650;

void draw_rect(detail::Gray& gray, int x0, int x1, int y0, int y1, uint8_t ink = 0) {
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            test_support::plot(gray, x, y, ink);
        }
    }
}

detail::SystemCore make_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 400;
    system.deg = kDeg;
    system.staff_lines = {40.0f, 70.0f, 100.0f, 130.0f, 160.0f};
    skeleton::SystemRow treble;
    treble.kind = skeleton::RowKind::kStaff;
    treble.lines = system.staff_lines;
    system.rows.push_back(treble);
    skeleton::SystemRow bass;
    bass.kind = skeleton::RowKind::kStaff;
    bass.lines = {260.0f, 290.0f, 320.0f, 350.0f, 380.0f};
    system.rows.push_back(bass);
    return system;
}

detail::Gray make_page() {
    detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
    // 谱线：两行各 5 线（只作行带几何/左缘证据，不参与小节线候选）。
    for (const int y : {40, 70, 100, 130, 160, 260, 290, 320, 350, 380}) {
        draw_rect(gray, 20, 980, y, y);
    }
    const int y_all0 = kRow0BandTop;
    const int y_all1 = kRow1BandBottom - 1;
    // 真小节线：100（两 band）、900（两 band）；400 只画上 band；700 上 band 完整、下 band
    // 只有 43px 残段（覆盖不足 0.90 → 下 band 无 run）。
    for (const int x : {kBarBoth, kBarEnd}) {
        draw_rect(gray, x, x + kBarWidth - 1, y_all0, y_all1);
    }
    draw_rect(gray, kBarTopOnly, kBarTopOnly + kBarWidth - 1, y_all0, kRow0BandBottom - 1);
    draw_rect(gray, kBarBroken, kBarBroken + kBarWidth - 1, y_all0, kRow0BandBottom - 1);
    draw_rect(gray, kBarBroken, kBarBroken + kBarWidth - 1, kRow1BandTop, kRow1BandTop + 42);
    // 上下行对齐的和弦符干 + 附着符头：上段覆盖上 band（38..220），下段覆盖下 band（200..382）。
    draw_rect(gray, kAlignedStemX, kAlignedStemX + 2, kRow0BandTop, 220);
    draw_rect(gray, kAlignedStemX, kAlignedStemX + 2, 200, kRow1BandBottom - 1);
    draw_rect(gray, kAlignedStemX - 35, kAlignedStemX + 2, 80, 120);  // 上符头（横向臂 > 0.6deg）
    draw_rect(gray, kAlignedStemX - 35, kAlignedStemX + 2, 300, 340); // 下符头
    // 仅上 band 的孤立细竖线（无符头附着）：覆盖上 band、宽 3px（0.10deg，非 barline 宽度）。
    draw_rect(gray, kLoneStemX, kLoneStemX + 2, kRow0BandTop, kRow0BandBottom - 1);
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

bool overlaps_any(const std::vector<detail::Run>& runs, int first, int last) {
    for (const detail::Run& run : runs) {
        if (run.first <= last && first <= run.last) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("skeleton 切分: 逐 staff 行分带扫描 + 按带证据合并（对齐符干/缺线兜底）",
          "[skeleton][split][task-10]") {
    const detail::SystemCore system = make_system();
    const skeleton::SkeletonThresholds thresholds;
    const detail::Gray gray = make_page();

    const auto runs = detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds);
    // 逐 band 证据合并结果：两 band 共识的 100/900 + 单 band 小节线笔画宽度的 400/700。
    REQUIRE(runs.size() == 4);
    CHECK(has_run(runs, kBarBoth, kBarBoth + kBarWidth - 1));
    CHECK(has_run(runs, kBarTopOnly, kBarTopOnly + kBarWidth - 1));
    CHECK(has_run(runs, kBarBroken, kBarBroken + kBarWidth - 1));
    CHECK(has_run(runs, kBarEnd, kBarEnd + kBarWidth - 1));
    // 对齐和弦符干（两 band 均有附着，逐 band 孤立判据必须拒绝）不造假；
    // 仅上 band 的孤立细竖线（非 barline 宽度，无其它 band 证据）也不得成为分界。
    CHECK_FALSE(overlaps_any(runs, kAlignedStemX, kAlignedStemX + 2));
    CHECK_FALSE(overlaps_any(runs, kLoneStemX, kLoneStemX + 2));

    std::vector<skeleton::SkeletonWarning> warnings;
    const auto boxes = detail::find_measure_boxes(gray, system, common::Rect{0, 0, kPageW, kPageH},
                                                  kCut, warnings, thresholds);
    // 分界中心 = 200..205→203 / 400..405→403 / 700..705→703 / 900..905→903；左界 staff_left=20；
    // 单 band 缺线的 400/700 仍切出完整小节；符干列 545/650 不切格。
    REQUIRE(boxes.size() == 4);
    CHECK(boxes[0].x == 20);
    CHECK(boxes[0].width == 183);
    CHECK(boxes[1].x == 203);
    CHECK(boxes[1].width == 200);
    CHECK(boxes[2].x == 403);
    CHECK(boxes[2].width == 300);
    CHECK(boxes[3].x == 703);
    CHECK(boxes[3].width == 200);
}

// T18（S11）：二值 3×3 闭运算把「重影」的 1px 缝并掉（3px + 1px 缝 + 1px 双小节线 → 单根
// 5px run）；同时单 staff 的宽度豁免不再短路附着判据——落入小节线宽度带（4.5–6.3px @deg30）
// 但有横向臂的 run（拍号字形笔画/符干）仍被拒。
TEST_CASE("skeleton 切分: T18 闭运算并重影缝，宽度带内带附着仍拒", "[skeleton][split][t18]") {
    const skeleton::SkeletonThresholds thresholds;
    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 200;
    system.deg = kDeg;
    system.staff_lines = {40.0f, 70.0f, 100.0f, 130.0f, 160.0f};
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.lines = system.staff_lines;
    system.rows.push_back(row);

    detail::Gray gray = test_support::blank_page(kPageW, 260, 255);
    for (const int y : {40, 70, 100, 130, 160}) {
        draw_rect(gray, 20, 980, y, y);
    }
    const int band_top = 38;
    const int band_bottom = 162;
    // 真小节线 200 / 900：5px（0.167deg 在 barline stroke width 带内）；首格 20..202=182px。
    draw_rect(gray, 200, 204, band_top, band_bottom);
    draw_rect(gray, 900, 904, band_top, band_bottom);
    // 500：3px + 1px 亮缝 + 1px（重影双小节线）→ 闭运算并成 500..504 单 run。
    draw_rect(gray, 500, 502, band_top, band_bottom);
    draw_rect(gray, 504, 504, band_top, band_bottom);
    // 700：5px 宽（在宽度带内）+ 左侧横向臂（符头/字形）→ 有附着，必须拒（不再宽度豁免）。
    draw_rect(gray, 700, 704, band_top, band_bottom);
    draw_rect(gray, 655, 704, 80, 95);

    // split_staff_band_runs 直接吃原灰度（闭运算只在 find_measure_boxes 入口做）：
    // 3px+1px 缝+1px 仍分开；1px 被 2px thin 门丢；700 的 5px 带附着 run 被拒。
    const auto runs = detail::split_staff_band_runs(gray, system, 0, kPageW, kCut, thresholds);
    CHECK(has_run(runs, 200, 204));
    CHECK(has_run(runs, 500, 502));
    CHECK(has_run(runs, 900, 904));
    CHECK_FALSE(overlaps_any(runs, 700, 704));

    // find_measure_boxes：闭运算把 500..502 + 504 并成 500..504（中心 502，而非未闭的 501）。
    std::vector<skeleton::SkeletonWarning> warnings;
    const auto boxes = detail::find_measure_boxes(gray, system, common::Rect{0, 0, kPageW, 260},
                                                  kCut, warnings, thresholds);
    CHECK(warnings.empty());
    REQUIRE(boxes.size() == 3);
    CHECK(boxes[0].x == 20);
    CHECK(boxes[0].x + boxes[0].width == 202); // 200..204 中心 202
    CHECK(boxes[1].x == 202);
    CHECK(boxes[1].x + boxes[1].width == 502); // 闭后 500..504 中心 502
    CHECK(boxes[2].x == 502);
    CHECK(boxes[2].x + boxes[2].width == 902); // 900..904 中心 902
}
