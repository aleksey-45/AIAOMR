#include "barline_evidence.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::skeleton::detail {
namespace {

constexpr double kRepeatDotRows[] = {1.5, 2.5};

} // namespace

std::vector<Run> scan_bar_runs(const Gray& gray, const BarScanSpec& spec) {
    std::vector<Run> runs;
    const int left = std::clamp(spec.x0, 0, gray.width);
    const int right = std::clamp(spec.x1, 0, gray.width);
    const int top = std::clamp(spec.y0, 0, gray.height);
    const int bottom = std::clamp(spec.y1, 0, gray.height);
    if (right <= left || bottom <= top) {
        return runs;
    }
    const double rows = static_cast<double>(bottom - top);
    const double core_cut = spec.cut * spec.core_ratio;
    for (int x = left; x < right; ++x) {
        int dark = 0;
        int core = 0;
        for (int y = top; y < bottom; ++y) {
            const double value = static_cast<double>(gray.at(x, y));
            if (value >= spec.cut) {
                continue;
            }
            ++dark;
            core += (spec.core_ratio > 0.0 && value < core_cut) ? 1 : 0;
        }
        const double coverage = static_cast<double>(dark) / rows;
        if (spec.coverage_inclusive ? coverage < spec.coverage : coverage <= spec.coverage) {
            continue;
        }
        if (spec.core_ratio > 0.0 && static_cast<double>(core) / rows < 0.5) {
            continue;
        }
        if (!runs.empty() && x - runs.back().last <= spec.column_gap) {
            runs.back().last = x;
        } else {
            runs.push_back(Run{x, x});
        }
    }
    if (spec.thin_filter_min_width > 0 &&
        std::any_of(runs.begin(), runs.end(),
                    [&](const Run& run) { return run.width() >= spec.thin_filter_min_width; })) {
        runs.erase(std::remove_if(
                       runs.begin(), runs.end(),
                       [&](const Run& run) { return run.width() < spec.thin_filter_min_width; }),
                   runs.end());
    }
    return runs;
}

std::vector<Cluster> cluster_bar_runs(const std::vector<Run>& runs, double gap) {
    std::vector<Cluster> clusters;
    for (const Run& run : runs) {
        if (clusters.empty() || static_cast<double>(run.first - clusters.back().last()) > gap) {
            clusters.emplace_back();
        }
        clusters.back().runs.push_back(run);
    }
    return clusters;
}

int count_repeat_dots(const Gray& gray, double cut, double staff_top, double staff_bottom,
                      RepeatDotRowFrame row_frame, int x0, int x1, double deg,
                      const SkeletonThresholds& thresholds) {
    const int y0 = std::max(0, static_cast<int>(std::lround(staff_top)));
    const int y1 = std::min(gray.height, static_cast<int>(std::lround(staff_bottom)) + 1);
    const int left = std::max(0, x0);
    const int right = std::min(gray.width, x1);
    if (right - left < 2 || y1 - y0 < 4) {
        return 0;
    }
    cv::Mat mat(y1 - y0, right - left, CV_8UC1);
    for (int y = 0; y < mat.rows; ++y) {
        for (int x = 0; x < mat.cols; ++x) {
            mat.at<uchar>(y, x) = gray.at(left + x, y0 + y) < cut ? 255 : 0;
        }
    }
    cv::Mat labels, stats, centroids;
    const int count = cv::connectedComponentsWithStats(mat, labels, stats, centroids, 8, CV_32S);
    const bool page_rows = row_frame == RepeatDotRowFrame::kPageStaffTop;
    const double max_side = thresholds.common.repeat_dot_max_deg * deg;
    const double tolerance = thresholds.common.repeat_dot_row_tol_deg * deg;
    const double row_base = page_rows ? staff_top : 0.0;
    const int min_area =
        static_cast<int>(std::lround(thresholds.common.repeat_dot_min_area_deg2 * deg * deg));
    int dots = 0;
    for (int index = 1; index < count; ++index) {
        const int width = stats.at<int>(index, cv::CC_STAT_WIDTH);
        const int height = stats.at<int>(index, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (width > max_side || height > max_side || area < min_area) {
            continue;
        }
        const double center_y = (page_rows ? static_cast<double>(y0) : 0.0) +
                                stats.at<int>(index, cv::CC_STAT_TOP) + height / 2.0;
        for (const double row_deg : kRepeatDotRows) {
            if (std::abs(center_y - (row_base + row_deg * deg)) <= tolerance) {
                ++dots;
                break;
            }
        }
    }
    return dots;
}

} // namespace aiaomr::skeleton::detail
