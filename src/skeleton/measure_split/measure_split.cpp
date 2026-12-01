#include "../internal/image.hpp"
#include "../internal/system_detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::skeleton::detail {
namespace {

// 反复圆点行的纵向位置：五线带第 1.5/2.5 deg 行（结构位置，不属于可调尺度）。
constexpr double kRepeatDotRows[] = {1.5, 2.5};

struct Run {
    int first{0};
    int last{0};
};

struct Cluster {
    std::vector<Run> runs;
    int first() const { return runs.front().first; }
    int last() const { return runs.back().last; }
    int center() const {
        return static_cast<int>(std::lround((first() + last()) / 2.0));
    }
};

// 在 [y0,y1) 行带内逐列统计暗像素覆盖，连续超阈值列合成一个 run。
std::vector<Run> column_runs(const Gray& gray, double cut, int x0, int x1, int y0, int y1,
                             double coverage) {
    std::vector<Run> runs;
    if (x1 <= x0 || y1 <= y0) {
        return runs;
    }
    const double rows = static_cast<double>(y1 - y0);
    for (int x = x0; x < x1; ++x) {
        int dark = 0;
        for (int y = y0; y < y1; ++y) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++dark;
            }
        }
        if (static_cast<double>(dark) / rows <= coverage) {
            continue;
        }
        if (!runs.empty() && x - runs.back().last <= 1) {
            runs.back().last = x;
        } else {
            runs.push_back(Run{x, x});
        }
    }
    return runs;
}

std::vector<Cluster> cluster_runs(const std::vector<Run>& runs, int gap) {
    std::vector<Cluster> clusters;
    for (const Run& run : runs) {
        if (!clusters.empty() && run.first - clusters.back().last() <= gap) {
            clusters.back().runs.push_back(run);
        } else {
            Cluster cluster;
            cluster.runs.push_back(run);
            clusters.push_back(std::move(cluster));
        }
    }
    return clusters;
}

// [x0,x1) 内是否存在 ≥2 个反复圆点。
bool has_repeat_dots(const Gray& gray, double cut, const SystemCore& system, int x0, int x1,
                     double deg, const SkeletonThresholds& thresholds) {
    const int y0 = std::max(0, static_cast<int>(std::lround(system.staff_lines.front())));
    const int y1 = std::min(gray.height,
                            static_cast<int>(std::lround(system.staff_lines.back())) + 1);
    x0 = std::max(0, x0);
    x1 = std::min(gray.width, x1);
    if (x1 - x0 < 2 || y1 - y0 < 4) {
        return false;
    }
    cv::Mat mat(y1 - y0, x1 - x0, CV_8UC1);
    for (int y = 0; y < mat.rows; ++y) {
        for (int x = 0; x < mat.cols; ++x) {
            mat.at<uchar>(y, x) = gray.at(x0 + x, y0 + y) < cut ? 255 : 0;
        }
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(mat, labels, stats, centroids, 8, CV_32S);
    const double max_side = thresholds.common.repeat_dot_max_deg * deg;
    int dots = 0;
    for (int index = 1; index < count; ++index) {
        const int width = stats.at<int>(index, cv::CC_STAT_WIDTH);
        const int height = stats.at<int>(index, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (width > max_side || height > max_side ||
            area < static_cast<int>(std::lround(thresholds.common.repeat_dot_min_area_deg2 * deg * deg))) {
            continue;
        }
        const double center_y = static_cast<double>(stats.at<int>(index, cv::CC_STAT_TOP)) +
                                height / 2.0;
        for (const double row_deg : kRepeatDotRows) {
            if (std::abs(center_y - row_deg * deg) <=
                thresholds.common.repeat_dot_row_tol_deg * deg) {
                ++dots;
                break;
            }
        }
    }
    return dots >= 2;
}

enum class RepeatSide { kNone, kLeft, kRight, kBoth };

// 反复记号相对簇的位置：|: 圆点在右，:| 圆点在左，:|: 两侧都有。
RepeatSide repeat_side(const Gray& gray, double cut, const SystemCore& system,
                       const Cluster& cluster, double deg,
                       const SkeletonThresholds& thresholds) {
    const int reach =
        static_cast<int>(std::lround(thresholds.common.repeat_dot_reach_deg * deg));
    const bool left = has_repeat_dots(gray, cut, system, cluster.first() - reach,
                                      cluster.first(), deg, thresholds);
    const bool right = has_repeat_dots(gray, cut, system, cluster.last() + 1,
                                       cluster.last() + 1 + reach, deg, thresholds);
    if (left && right) {
        return RepeatSide::kBoth;
    }
    if (right) {
        return RepeatSide::kRight;
    }
    if (left) {
        return RepeatSide::kLeft;
    }
    return RepeatSide::kNone;
}

// 内部小节线个数：排除系统首尾贴边的竖线。
int interior_count(const std::vector<Run>& runs, int x0, int x1, double deg,
                   const SkeletonThresholds& thresholds) {
    const int margin =
        static_cast<int>(std::lround(thresholds.split.interior_margin_deg * deg));
    int count = 0;
    for (const Run& run : runs) {
        if (run.first > x0 + margin && run.last < x1 - margin) {
            ++count;
        }
    }
    return count;
}

// 视频 UI 的细竖线（1px 宽，如进度条/高亮框边）会被当成小节线；真实小节线约 0.1deg 宽。
// 只在同一带存在更宽的小节线时丢弃 1px run，整页都是 1px 细线的刻印版不受影响。
std::vector<Run> filter_thin_runs(const std::vector<Run>& runs) {
    bool has_wide = false;
    for (const Run& run : runs) {
        if (run.last - run.first + 1 >= 2) {
            has_wide = true;
            break;
        }
    }
    if (!has_wide) {
        return runs;
    }
    std::vector<Run> kept;
    kept.reserve(runs.size());
    for (const Run& run : runs) {
        if (run.last - run.first + 1 >= 2) {
            kept.push_back(run);
        }
    }
    return kept;
}

}  // namespace

std::vector<common::Rect> find_measure_boxes(const Gray& gray, const SystemCore& system,
                                             const common::Rect& content, double cut,
                                             std::vector<SkeletonWarning>& warnings,
                                             const SkeletonThresholds& thresholds) {
    std::vector<common::Rect> boxes;
    if (gray.empty() || system.staff_lines.empty()) {
        return boxes;
    }
    const int x0 = std::max(0, std::min(content.x, gray.width));
    const int x1 = std::max(x0, std::min(content.x1(), gray.width));
    if (x1 - x0 < 4) {
        warnings.push_back({"no_barlines", "content band too small", std::nullopt});
        return boxes;
    }
    const auto clamp_row = [&gray](int y) {
        return std::max(0, std::min(gray.height, y));
    };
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
        staff_top = clamp_row(
            static_cast<int>(std::lround(staff_rows.front()->lines.front())) - 2);
        staff_bottom = clamp_row(
            static_cast<int>(std::lround(staff_rows.back()->lines.back())) + 3);
    } else {
        staff_top =
            clamp_row(static_cast<int>(std::lround(system.staff_lines.front())) - 2);
        staff_bottom =
            clamp_row(static_cast<int>(std::lround(system.staff_lines.back())) + 3);
    }
    std::vector<Run> staff_runs =
        filter_thin_runs(column_runs(gray, cut, x0, x1, staff_top, staff_bottom,
                                     thresholds.split.staff_bar_coverage));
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
                const std::vector<Run> row_runs =
                    column_runs(gray, cut, x0, x1, row_top, row_bottom,
                                thresholds.split.staff_bar_coverage);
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
    std::vector<Run> tab_runs;
    bool tab_band_trusted = false;
    if (!system.tab_lines.empty()) {
        const int tab_top =
            clamp_row(static_cast<int>(std::lround(system.tab_lines.front())) - 2);
        const int tab_bottom =
            clamp_row(static_cast<int>(std::lround(system.tab_lines.back())) + 3);
        // 不完整 TAB 带（拼接缝把 4 弦切成 2–3 弦）太窄，按 TAB 带判小节线不可靠，
        // 这类系统回退五线带。完整 4 弦带的实际高度约 3*1.5deg。
        tab_band_trusted = (tab_bottom - tab_top) >=
                           static_cast<int>(std::lround(thresholds.split.tab_band_trusted_deg *
                                                        system.deg));
        tab_runs = filter_thin_runs(column_runs(gray, cut, x0, x1, tab_top, tab_bottom,
                                                thresholds.split.tab_bar_coverage));
    }

    // 按证据选带：TAB 带完整且能切出内部小节线就用 TAB 带；否则看五线带；
    // 两带都只有首尾竖线时退回竖线多的那一带（单格系统只剩 1 个框）。
    std::vector<Run> runs;
    bool using_tab = false;
    if (tab_band_trusted && interior_count(tab_runs, x0, x1, system.deg, thresholds) >= 1) {
        runs = tab_runs;
        using_tab = true;
    } else if (interior_count(staff_runs, x0, x1, system.deg, thresholds) >= 1) {
        runs = staff_runs;
    } else if (tab_runs.size() >= 2) {
        runs = tab_runs;
        using_tab = true;
    } else if (staff_runs.size() >= 2) {
        runs = staff_runs;
    } else {
        runs = tab_runs.empty() ? staff_runs : tab_runs;
        using_tab = !tab_runs.empty();
    }

    // 右缘终止小节线可能只画在某一带（视频里 TAB 带或五线带都出现过缺失）。
    // 所选带没到达右缘时，从另一带补一条贴右缘的竖线，避免把最后一个真小节并进前一格。
    if (runs.size() >= 2) {
        const std::vector<Run>& other = using_tab ? staff_runs : tab_runs;
        const int last = runs.back().last;
        if (last < x1 - static_cast<int>(std::lround(thresholds.split.edge_gap_deg *
                                                     system.deg))) {
            const int near_right = x1 - static_cast<int>(std::lround(
                                            thresholds.split.edge_take_deg * system.deg));
            const int clear_of_last = last + static_cast<int>(std::lround(
                                                 thresholds.split.edge_clear_deg *
                                                 system.deg));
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

    if (runs.size() < 2) {
        warnings.push_back({"no_barlines", "fewer than two consistent barlines", std::nullopt});
        boxes.push_back(common::Rect{x0, system.top, x1 - x0, system.bottom - system.top});
        return boxes;
    }
    const int cluster_gap =
        std::max(1, static_cast<int>(std::lround(thresholds.split.bar_cluster_gap_deg * system.deg)));
    const std::vector<Cluster> clusters = cluster_runs(runs, cluster_gap);

    std::vector<int> dividers;
    dividers.reserve(clusters.size());
    for (std::size_t index = 0; index < clusters.size(); ++index) {
        const Cluster& cluster = clusters[index];
        // 行首反复 |: 是 header 的一部分（第一格连 header 一起裁）；
        // 第二簇即行首竖线之后的第一个分界，此时出现反复起点就并入第一格。
        if (index == 1 && clusters.size() >= 3 && cluster.runs.size() >= 2 &&
            repeat_side(gray, cut, system, cluster, system.deg, thresholds) ==
                RepeatSide::kRight) {
            continue;
        }
        dividers.push_back(cluster.center());
    }
    if (dividers.size() < 2) {
        warnings.push_back({"no_barlines", "no measure box after bar filtering", std::nullopt});
        boxes.push_back(common::Rect{x0, system.top, x1 - x0, system.bottom - system.top});
        return boxes;
    }
    for (std::size_t index = 1; index < dividers.size(); ++index) {
        const int left = dividers[index - 1];
        const int right = dividers[index];
        if (right - left < std::max(1, static_cast<int>(std::lround(thresholds.split.min_measure_width_deg * system.deg)))) {
            continue;
        }
        boxes.push_back(
            common::Rect{left, system.top, right - left, system.bottom - system.top});
    }
    if (boxes.empty()) {
        warnings.push_back({"no_barlines", "no measure box after bar filtering", std::nullopt});
    }
    return boxes;
}

}  // namespace aiaomr::skeleton::detail
