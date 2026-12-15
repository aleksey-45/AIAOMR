#pragma once

// measure_split 内部分阶段 helper：竖线 run 证据、反复记号合并、带选择、右缘补线与尾格伪格判定。
// 只供 measure_split.cpp 与 skeleton 单测使用；不跨层暴露，公共 API 不变。
// 坐标均为 purified page 坐标；各阶段与拆分前 find_measure_boxes 的对应代码逐段等价。

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "internal/image.hpp"
#include "internal/system_detect.hpp"

namespace aiaomr::skeleton::detail {

struct Run {
    int first{0};
    int last{0};
};

struct Cluster {
    std::vector<Run> runs;
    int first() const {
        return runs.front().first;
    }
    int last() const {
        return runs.back().last;
    }
    int center() const {
        return static_cast<int>(std::lround((first() + last()) / 2.0));
    }
};

// 反复记号相对簇的位置：|: 圆点在右，:| 圆点在左，:|: 两侧都有。
enum class RepeatSide { kNone, kLeft, kRight, kBoth };

// --- 列 run / 反复圆点证据（实现在 measure_split.cpp） ---

// 在 [y0,y1) 行带内逐列统计暗像素覆盖，连续超阈值列合成一个 run。
// core_ratio>0 时再要求列内有足够比例的“深墨”像素：小节线通常用与谱线同级的重墨，
// 低分辨率渲染里的符干/符尾是浅灰，单看暗像素覆盖率会把符干误判成小节线。
std::vector<Run> column_runs(const Gray& gray, double cut, int x0, int x1, int y0, int y1,
                             double coverage, double core_ratio = 0.0);
std::vector<Cluster> cluster_runs(const std::vector<Run>& runs, int gap);
// [x0,x1) 内是否存在 ≥2 个反复圆点。
bool has_repeat_dots(const Gray& gray, double cut, const SystemCore& system, int x0, int x1,
                     double deg, const SkeletonThresholds& thresholds);
RepeatSide repeat_side(const Gray& gray, double cut, const SystemCore& system,
                       const Cluster& cluster, double deg, const SkeletonThresholds& thresholds);
// 内部小节线个数：排除系统首尾贴边的竖线。
int interior_count(const std::vector<Run>& runs, int x0, int x1, double deg,
                   const SkeletonThresholds& thresholds);
// 视频 UI 的细竖线（1px 宽，如进度条/高亮框边）会被当成小节线；真实小节线约 0.1deg 宽。
// 只在同一带存在更宽的小节线时丢弃细 run，整页都是细线的刻印版不受影响。
std::vector<Run> filter_thin_runs(const std::vector<Run>& runs, int min_width = 2);

// --- 尾格伪格证据（实现在 measure_split.cpp） ---

// 尾格内部（去掉谱线/TAB 弦线行与左右边界列）是否有内容墨迹。
bool tail_box_has_content_ink(const Gray& gray, const common::Rect& box,
                              const std::vector<float>& line_ys, double cut, int edge_px);
// 一段竖直 run（[x_begin,x_end] 列）是否贯穿整页内容高度：整页边框线从内容顶附近一直到
// 内容底附近，竖向覆盖率 >=85%；普通小节线只覆盖谱带，顶/底会留出大片空白。
bool column_run_spans_content(const Gray& gray, int x_begin, int x_end, const common::Rect& content,
                              double cut, int edge_px);
// 尾格页面边框伪格判定：两条独立证据同时成立才丢弃尾格。
bool page_border_tail_is_pseudocell(bool tail_has_content_ink, bool right_boundary_spans_page);

// --- 分阶段 helper：原 find_measure_boxes 顺序搬移 ---

// staff 带竖线 run：多 staff 行时用整组系统带；贯穿带断线时退回“每行同一 x 都有竖线”的交集。
inline std::vector<Run> split_staff_band_runs(const Gray& gray, const SystemCore& system, int x0,
                                              int x1, double cut,
                                              const SkeletonThresholds& thresholds) {
    const auto clamp_row = [&gray](int y) { return std::max(0, std::min(gray.height, y)); };
    std::vector<const SystemRow*> staff_rows;
    for (const SystemRow& row : system.rows) {
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            staff_rows.push_back(&row);
        }
    }
    int staff_top = 0;
    int staff_bottom = 0;
    if (staff_rows.size() > 1) {
        // 多 staff 行（如钢琴双谱表）：小节线贯穿整组谱表，符干只覆盖单行。
        // 用整个系统带（首行顶 → 末行底）判竖线；断线时退回“每行都有竖线”的交集。
        staff_top = clamp_row(static_cast<int>(std::lround(staff_rows.front()->lines.front())) - 2);
        staff_bottom =
            clamp_row(static_cast<int>(std::lround(staff_rows.back()->lines.back())) + 3);
    } else {
        staff_top = clamp_row(static_cast<int>(std::lround(system.staff_lines.front())) - 2);
        staff_bottom = clamp_row(static_cast<int>(std::lround(system.staff_lines.back())) + 3);
    }
    std::vector<Run> staff_runs = filter_thin_runs(
        column_runs(gray, cut, x0, x1, staff_top, staff_bottom, thresholds.split.staff_bar_coverage,
                    staff_rows.size() > 1 ? 0.0 : 0.55),
        staff_rows.size() > 1 ? 2 : 3);
    if (staff_rows.size() > 1 && interior_count(staff_runs, x0, x1, system.deg, thresholds) < 1) {
        // 贯穿带断线（扫描/视频帧）：要求每个 staff 行在同一 x 都有竖线，取交集。
        std::vector<Run> intersection;
        for (const Run& base : staff_runs) {
            bool everywhere = true;
            for (const SystemRow* row : staff_rows) {
                const int row_top =
                    clamp_row(static_cast<int>(std::lround(row->lines.front())) - 2);
                const int row_bottom =
                    clamp_row(static_cast<int>(std::lround(row->lines.back())) + 3);
                const std::vector<Run> row_runs = column_runs(
                    gray, cut, x0, x1, row_top, row_bottom, thresholds.split.staff_bar_coverage);
                bool hit = false;
                for (const Run& run : row_runs) {
                    if (run.last >= base.first && run.first <= base.last) {
                        hit = true;
                        break;
                    }
                }
                if (!hit) {
                    everywhere = false;
                    break;
                }
            }
            if (everywhere) {
                intersection.push_back(base);
            }
        }
        if (!intersection.empty()) {
            staff_runs = std::move(intersection);
        }
    }
    return staff_runs;
}

struct TabBandRuns {
    std::vector<Run> runs;
    bool trusted{false};
};

// TAB 带竖线 run；不完整 TAB 带（拼接缝把 4 弦切成 2–3 弦）太窄，按 TAB 带判小节线不可靠，
// 这类系统回退五线带。完整 4 弦带的实际高度约 3*1.5deg。
inline TabBandRuns split_tab_band_runs(const Gray& gray, const SystemCore& system, int x0, int x1,
                                       double cut, const SkeletonThresholds& thresholds) {
    TabBandRuns result;
    if (system.tab_lines.empty()) {
        return result;
    }
    const auto clamp_row = [&gray](int y) { return std::max(0, std::min(gray.height, y)); };
    const int tab_top = clamp_row(static_cast<int>(std::lround(system.tab_lines.front())) - 2);
    const int tab_bottom = clamp_row(static_cast<int>(std::lround(system.tab_lines.back())) + 3);
    result.trusted =
        (tab_bottom - tab_top) >=
        static_cast<int>(std::lround(thresholds.split.tab_band_trusted_deg * system.deg));
    result.runs = filter_thin_runs(
        column_runs(gray, cut, x0, x1, tab_top, tab_bottom, thresholds.split.tab_bar_coverage));
    return result;
}

// 按证据选带：TAB 带完整且能切出内部小节线就用 TAB 带；否则看五线带；
// 两带都只有首尾竖线时退回竖线多的那一带（单格系统只剩 1 个框）。
inline std::vector<Run> split_select_bar_runs(const std::vector<Run>& staff_runs,
                                              const std::vector<Run>& tab_runs,
                                              bool tab_band_trusted, int x0, int x1, double deg,
                                              const SkeletonThresholds& thresholds,
                                              bool& using_tab) {
    using_tab = false;
    if (tab_band_trusted && interior_count(tab_runs, x0, x1, deg, thresholds) >= 1) {
        using_tab = true;
        return tab_runs;
    }
    if (interior_count(staff_runs, x0, x1, deg, thresholds) >= 1) {
        return staff_runs;
    }
    if (tab_runs.size() >= 2) {
        using_tab = true;
        return tab_runs;
    }
    if (staff_runs.size() >= 2) {
        return staff_runs;
    }
    using_tab = !tab_runs.empty();
    return tab_runs.empty() ? staff_runs : tab_runs;
}

// 右缘终止小节线可能只画在某一带（视频里 TAB 带或五线带都出现过缺失）。
// 所选带没到达右缘时，从另一带补一条贴右缘的竖线，避免把最后一个真小节并进前一格。
inline void split_extend_runs_to_right_edge(std::vector<Run>& runs, const std::vector<Run>& other,
                                            int x1, double deg,
                                            const SkeletonThresholds& thresholds) {
    if (runs.size() < 2) {
        return;
    }
    const int last = runs.back().last;
    if (last < x1 - static_cast<int>(std::lround(thresholds.split.edge_gap_deg * deg))) {
        const int near_right =
            x1 - static_cast<int>(std::lround(thresholds.split.edge_take_deg * deg));
        const int clear_of_last =
            last + static_cast<int>(std::lround(thresholds.split.edge_clear_deg * deg));
        for (const Run& run : other) {
            if (run.first > near_right && run.first > clear_of_last) {
                runs.push_back(run);
                std::sort(runs.begin(), runs.end(),
                          [](const Run& a, const Run& b) { return a.first < b.first; });
                break;
            }
        }
    }
}

// 扫描页右缘的整页边框线会在末小节之后切出一个空白伪尾格（不是小节）。不再按宽度比例
// 猜：真窄小节（如 6/8 换拍后的尾格）会被比例规则误丢。只有“尾格内无内容墨迹”且
// “右边界竖线贯穿整页”两条独立证据同时成立才丢；其余情况保留尾格。
inline void split_drop_page_border_tail(const Gray& gray, const SystemCore& system,
                                        const common::Rect& content, double cut,
                                        const Cluster& tail_right_cluster,
                                        std::vector<common::Rect>& boxes) {
    if (boxes.size() <= 1) {
        return;
    }
    const int edge_px = std::max(4, static_cast<int>(std::lround(0.5 * system.deg)));
    const int span_tol_px = std::max(2, static_cast<int>(std::lround(0.5 * system.deg)));
    std::vector<float> line_ys;
    for (const SystemRow& row : system.rows) {
        line_ys.insert(line_ys.end(), row.lines.begin(), row.lines.end());
    }
    if (line_ys.empty()) {
        line_ys = system.staff_lines;
        line_ys.insert(line_ys.end(), system.tab_lines.begin(), system.tab_lines.end());
    }
    const bool tail_ink = tail_box_has_content_ink(gray, boxes.back(), line_ys, cut, edge_px);
    bool border_like = false;
    for (const Run& run : tail_right_cluster.runs) {
        if (column_run_spans_content(gray, run.first, run.last, content, cut, span_tol_px)) {
            border_like = true;
            break;
        }
    }
    if (page_border_tail_is_pseudocell(tail_ink, border_like)) {
        boxes.pop_back();
    }
}

// 分界簇 → 小节框：行首反复 |: 的第二簇并入第一格；按最小宽度过滤；末格按伪尾格证据决定去留。
// 无足够分界/无合格框时保持原 warning 与兜底框语义（不猜）。
inline std::vector<common::Rect>
split_build_measure_boxes(const Gray& gray, const SystemCore& system, const common::Rect& content,
                          const std::vector<Run>& runs, int x0, int x1, double cut,
                          const SkeletonThresholds& thresholds,
                          std::vector<SkeletonWarning>& warnings) {
    const int cluster_gap = std::max(
        1, static_cast<int>(std::lround(thresholds.split.bar_cluster_gap_deg * system.deg)));
    const std::vector<Cluster> clusters = cluster_runs(runs, cluster_gap);

    std::vector<int> dividers;
    std::vector<const Cluster*> divider_clusters;
    dividers.reserve(clusters.size());
    divider_clusters.reserve(clusters.size());
    for (std::size_t index = 0; index < clusters.size(); ++index) {
        const Cluster& cluster = clusters[index];
        // 行首反复 |: 是 header 的一部分（第一格连 header 一起裁）；
        // 第二簇即行首竖线之后的第一个分界，此时出现反复起点就并入第一格。
        if (index == 1 && clusters.size() >= 3 && cluster.runs.size() >= 2 &&
            repeat_side(gray, cut, system, cluster, system.deg, thresholds) == RepeatSide::kRight) {
            continue;
        }
        dividers.push_back(cluster.center());
        divider_clusters.push_back(&cluster);
    }
    std::vector<common::Rect> boxes;
    if (dividers.size() < 2) {
        warnings.push_back({"no_barlines", "no measure box after bar filtering", std::nullopt});
        boxes.push_back(common::Rect{x0, system.top, x1 - x0, system.bottom - system.top});
        return boxes;
    }
    const Cluster* tail_right_cluster = nullptr;
    for (std::size_t index = 1; index < dividers.size(); ++index) {
        const int left = dividers[index - 1];
        const int right = dividers[index];
        if (right - left < std::max(1, static_cast<int>(std::lround(
                                           thresholds.split.min_measure_width_deg * system.deg)))) {
            continue;
        }
        boxes.push_back(common::Rect{left, system.top, right - left, system.bottom - system.top});
        tail_right_cluster = divider_clusters[index];
    }
    if (boxes.empty()) {
        warnings.push_back({"no_barlines", "no measure box after bar filtering", std::nullopt});
        return boxes;
    }
    if (boxes.size() > 1 && tail_right_cluster != nullptr) {
        split_drop_page_border_tail(gray, system, content, cut, *tail_right_cluster, boxes);
    }
    return boxes;
}

} // namespace aiaomr::skeleton::detail
