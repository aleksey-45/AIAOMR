#include "measure_split_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::skeleton::detail {
namespace {

// 反复圆点行的纵向位置：五线带第 1.5/2.5 deg 行（结构位置，不属于可调尺度）。
constexpr double kRepeatDotRows[] = {1.5, 2.5};

bool row_matches_line(int y, const std::vector<float>& line_ys, int pad) {
    for (const float line_y : line_ys) {
        if (std::abs(y - static_cast<int>(std::lround(line_y))) <= pad) {
            return true;
        }
    }
    return false;
}

} // namespace

std::vector<Run> column_runs(const Gray& gray, double cut, int x0, int x1, int y0, int y1,
                             double coverage, double core_ratio) {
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

bool has_repeat_dots(const Gray& gray, double cut, const SystemCore& system, int x0, int x1,
                     double deg, const SkeletonThresholds& thresholds) {
    const int y0 = std::max(0, static_cast<int>(std::lround(system.staff_lines.front())));
    const int y1 =
        std::min(gray.height, static_cast<int>(std::lround(system.staff_lines.back())) + 1);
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
            area < static_cast<int>(
                       std::lround(thresholds.common.repeat_dot_min_area_deg2 * deg * deg))) {
            continue;
        }
        const double center_y =
            static_cast<double>(stats.at<int>(index, cv::CC_STAT_TOP)) + height / 2.0;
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

RepeatSide repeat_side(const Gray& gray, double cut, const SystemCore& system,
                       const Cluster& cluster, double deg, const SkeletonThresholds& thresholds) {
    const int reach = static_cast<int>(std::lround(thresholds.common.repeat_dot_reach_deg * deg));
    const bool left = has_repeat_dots(gray, cut, system, cluster.first() - reach, cluster.first(),
                                      deg, thresholds);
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

int interior_count(const std::vector<Run>& runs, int x0, int x1, double deg,
                   const SkeletonThresholds& thresholds) {
    const int margin = static_cast<int>(std::lround(thresholds.split.interior_margin_deg * deg));
    int count = 0;
    for (const Run& run : runs) {
        if (run.first > x0 + margin && run.last < x1 - margin) {
            ++count;
        }
    }
    return count;
}

std::vector<Run> filter_thin_runs(const std::vector<Run>& runs, int min_width) {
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
    const std::vector<Run> staff_runs =
        split_staff_band_runs(gray, system, x0, x1, cut, thresholds);
    const TabBandRuns tab = split_tab_band_runs(gray, system, x0, x1, cut, thresholds);
    bool using_tab = false;
    std::vector<Run> runs = split_select_bar_runs(staff_runs, tab.runs, tab.trusted, x0, x1,
                                                  system.deg, thresholds, using_tab);
    // 右缘终止小节线可能只画在某一带（视频里 TAB 带或五线带都出现过缺失）。
    // 所选带没到达右缘时，从另一带补一条贴右缘的竖线，避免把最后一个真小节并进前一格。
    split_extend_runs_to_right_edge(runs, using_tab ? staff_runs : tab.runs, x1, system.deg,
                                    thresholds);
    if (runs.size() < 2) {
        warnings.push_back({"no_barlines", "fewer than two consistent barlines", std::nullopt});
        boxes.push_back(common::Rect{x0, system.top, x1 - x0, system.bottom - system.top});
        return boxes;
    }
    return split_build_measure_boxes(gray, system, content, runs, x0, x1, cut, thresholds,
                                     warnings);
}

} // namespace aiaomr::skeleton::detail
