#include "internal/image.hpp"
#include "internal/system_detect.hpp"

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
// core_ratio>0 时再要求列内有足够比例的“深墨”像素：小节线通常用与谱线同级的重墨，
// 低分辨率渲染里的符干/符尾是浅灰，单看暗像素覆盖率会把符干误判成小节线。
std::vector<Run> column_runs(const Gray& gray, double cut, int x0, int x1, int y0, int y1,
                             double coverage, double core_ratio = 0.0) {
    std::vector<Run> runs;
    if (x1 <= x0 || y1 <= y0) {
        return runs;
    }
    const double rows = static_cast<double>(y1 - y0);
    const double core_cut = cut * core_ratio;
    for (int x = x0; x < x1; ++x) {
        int dark = 0;
        int core = 0;
        for (int y = y0; y < y1; ++y) {
            const double value = static_cast<double>(gray.at(x, y));
            if (value < cut) {
                ++dark;
                if (core_ratio > 0.0 && value < core_cut) {
                    ++core;
                }
            }
        }
        if (static_cast<double>(dark) / rows <= coverage) {
            continue;
        }
        if (core_ratio > 0.0 && static_cast<double>(core) / rows < 0.5) {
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
// 只在同一带存在更宽的小节线时丢弃细 run，整页都是细线的刻印版不受影响。
// 单 staff 系统没有 TAB 带可交叉验证，符干会被放大成 2px；此时要求 >=3px（小节线净化后 3–4px）。
std::vector<Run> filter_thin_runs(const std::vector<Run>& runs, int min_width = 2) {
    bool has_wide = false;
    for (const Run& run : runs) {
        if (run.last - run.first + 1 >= min_width) {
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
        if (run.last - run.first + 1 >= min_width) {
            kept.push_back(run);
        }
    }
    return kept;
}

bool row_matches_line(int y, const std::vector<float>& line_ys, int pad) {
    for (const float line_y : line_ys) {
        if (std::abs(y - static_cast<int>(std::lround(line_y))) <= pad) {
            return true;
        }
    }
    return false;
}

}  // namespace

// 尾格内部（去掉谱线/TAB 弦线行与左右边界列）是否有内容墨迹。
bool tail_box_has_content_ink(const Gray& gray, const common::Rect& box,
                              const std::vector<float>& line_ys, double cut, int edge_px) {
    const int x0 = std::clamp(box.x + edge_px, 0, gray.width);
    const int x1 = std::clamp(box.x1() - edge_px, 0, gray.width);
    const int y0 = std::clamp(box.y, 0, gray.height);
    const int y1 = std::clamp(box.y1(), 0, gray.height);
    if (x1 <= x0 || y1 <= y0) {
        return false;
    }
    for (int x = x0; x < x1; ++x) {
        for (int y = y0; y < y1; ++y) {
            if (row_matches_line(y, line_ys, 2)) {
                continue;
            }
            if (static_cast<double>(gray.at(x, y)) < cut) {
                return true;
            }
        }
    }
    return false;
}

// 一段竖直 run（[x_begin,x_end] 列）是否贯穿整页内容高度：整页边框线从内容顶附近一直到
// 内容底附近，竖向覆盖率 >=85%；普通小节线只覆盖谱带，顶/底会留出大片空白。
bool column_run_spans_content(const Gray& gray, int x_begin, int x_end, const common::Rect& content,
                              double cut, int edge_px) {
    if (gray.empty()) {
        return false;
    }
    const int top = std::clamp(content.y, 0, gray.height);
    const int bottom = std::clamp(content.y1(), 0, gray.height);
    const int height = bottom - top;
    if (height < 4) {
        return false;
    }
    const int min_dark = (height * 85 + 99) / 100;
    const int start_x = std::clamp(x_begin, 0, gray.width - 1);
    const int stop_x = std::clamp(x_end, 0, gray.width - 1);
    for (int x = start_x; x <= stop_x; ++x) {
        int dark = 0;
        int first = -1;
        int last = -1;
        for (int y = top; y < bottom; ++y) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++dark;
                if (first < 0) {
                    first = y;
                }
                last = y;
            }
        }
        if (dark >= min_dark && first >= 0 && first <= top + edge_px &&
            last >= bottom - 1 - edge_px) {
            return true;
        }
    }
    return false;
}

// 尾格页面边框伪格判定：两条独立证据同时成立才丢弃尾格。
// - 尾格内部除谱线/TAB 弦线与左右边界列外没有任何内容墨迹；
// - 尾格右边界竖线贯穿整页内容高度（扫描页右缘的整页边框线），而不是只覆盖谱带的小节线。
// 任一不成立就保留：窄尾小节（如 6/8 换拍后的尾格）有音符/休止/TAB 品数墨迹，右边界是
// 普通小节线；空白但右边界只是小节线的真尾格也保留（宁可不丢真小节）。
bool page_border_tail_is_pseudocell(bool tail_has_content_ink, bool right_boundary_spans_page) {
    return !tail_has_content_ink && right_boundary_spans_page;
}

std::vector<common::Rect> find_measure_boxes(const Gray& gray, const SystemCore& system,
                                             const common::Rect& content, double cut,
                                             std::vector<SkeletonWarning>& warnings,
                                             const SkeletonThresholds& thresholds) {
    std::vector<common::Rect> boxes;
    if (gray.empty()) {
        return boxes;
    }
    // TAB-only（无五线行）暂不支持小节切分：不猜 TAB 带边界，也不在这里静默；
    // 根因 warning 由 api 层 system_plan 带 page/system 记录。
    if (system.staff_lines.empty()) {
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
    std::vector<const Cluster*> divider_clusters;
    dividers.reserve(clusters.size());
    divider_clusters.reserve(clusters.size());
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
        divider_clusters.push_back(&cluster);
    }
    if (dividers.size() < 2) {
        warnings.push_back({"no_barlines", "no measure box after bar filtering", std::nullopt});
        boxes.push_back(common::Rect{x0, system.top, x1 - x0, system.bottom - system.top});
        return boxes;
    }
    const Cluster* tail_right_cluster = nullptr;
    for (std::size_t index = 1; index < dividers.size(); ++index) {
        const int left = dividers[index - 1];
        const int right = dividers[index];
        if (right - left < std::max(1, static_cast<int>(std::lround(thresholds.split.min_measure_width_deg * system.deg)))) {
            continue;
        }
        boxes.push_back(
            common::Rect{left, system.top, right - left, system.bottom - system.top});
        tail_right_cluster = divider_clusters[index];
    }
    if (boxes.empty()) {
        warnings.push_back({"no_barlines", "no measure box after bar filtering", std::nullopt});
        return boxes;
    }
    // 扫描页右缘的整页边框线会在末小节之后切出一个空白伪尾格（不是小节）。不再按宽度比例
    // 猜：真窄小节（如 6/8 换拍后的尾格）会被比例规则误丢。只有“尾格内无内容墨迹”且
    // “右边界竖线贯穿整页”两条独立证据同时成立才丢；其余情况保留尾格。
    if (boxes.size() > 1 && tail_right_cluster != nullptr) {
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
        for (const Run& run : tail_right_cluster->runs) {
            if (column_run_spans_content(gray, run.first, run.last, content, cut, span_tol_px)) {
                border_like = true;
                break;
            }
        }
        if (page_border_tail_is_pseudocell(tail_ink, border_like)) {
            boxes.pop_back();
        }
    }
    return boxes;
}

}  // namespace aiaomr::skeleton::detail
