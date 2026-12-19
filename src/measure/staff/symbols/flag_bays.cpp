#include "flag_scan.hpp"

#include "flag_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::staff {

BayResult count_flag_bays(const std::vector<common::PointF>& ink, double deg,
                          const StaffSymbolOptions::Flags& options) {
    BayResult result;
    if (deg <= 0.0 || ink.size() < deg_area(options.min_ink_area_deg2, deg, 8)) {
        return result;
    }
    int min_x = std::numeric_limits<int>::max();
    int max_x = std::numeric_limits<int>::min();
    int min_y = std::numeric_limits<int>::max();
    int max_y = std::numeric_limits<int>::min();
    for (const common::PointF& point : ink) {
        const int x = static_cast<int>(std::lround(point.x));
        const int y = static_cast<int>(std::lround(point.y));
        min_x = std::min(min_x, x);
        max_x = std::max(max_x, x);
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    }
    const int margin = std::max(1, static_cast<int>(std::lround(0.15 * deg)));
    min_x = std::max(0, min_x - margin);
    min_y = std::max(0, min_y - margin);
    max_x += margin + std::max(1, static_cast<int>(std::lround(0.15 * deg)));
    max_y += margin;
    const int width = max_x - min_x + 1;
    const int height = max_y - min_y + 1;
    if (width < deg_px(options.min_box_deg, deg, 3) ||
        height < deg_px(options.min_box_deg, deg, 3)) {
        return result;
    }
    cv::Mat barrier = cv::Mat::zeros(height, width, CV_8U);
    for (const common::PointF& point : ink) {
        const int x = static_cast<int>(std::lround(point.x)) - min_x;
        const int y = static_cast<int>(std::lround(point.y)) - min_y;
        if (x >= 0 && y >= 0 && x < width && y < height) {
            barrier.at<uint8_t>(y, x) = 255;
        }
    }
    // 细长水平线（staff/ledger）在白区连通性里可穿越；不删真实笔画。
    for (int y = 0; y < height; ++y) {
        int run_start = -1;
        for (int x = 0; x <= width; ++x) {
            const bool dark = x < width && barrier.at<uint8_t>(y, x) != 0;
            if (dark && run_start < 0) {
                run_start = x;
            }
            if (!dark && run_start >= 0) {
                const int run_len = x - run_start;
                if (run_len >= std::max(6, width * 2 / 3)) {
                    int thickness = 1;
                    for (int offset = 1; offset <= 2; ++offset) {
                        bool above = false;
                        bool below = false;
                        for (int xx = run_start; xx < x; ++xx) {
                            above = above ||
                                    (y - offset >= 0 && barrier.at<uint8_t>(y - offset, xx) != 0);
                            below = below || (y + offset < height &&
                                              barrier.at<uint8_t>(y + offset, xx) != 0);
                        }
                        if (above || below) {
                            ++thickness;
                        }
                    }
                    if (thickness <= deg_px(options.bay_mask_max_thickness_deg, deg, 2)) {
                        for (int xx = run_start; xx < x; ++xx) {
                            barrier.at<uint8_t>(y, xx) = 0;
                        }
                    }
                }
                run_start = -1;
            }
        }
    }
    cv::Mat white = cv::Mat::zeros(height, width, CV_8U);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (barrier.at<uint8_t>(y, x) == 0) {
                white.at<uint8_t>(y, x) = 255;
            }
        }
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(white, labels, stats, centroids, 8, CV_32S);
    if (count <= 1) {
        return result;
    }
    cv::Mat bay_distance;
    cv::Mat barrier_distance;
    cv::distanceTransform(white, bay_distance, cv::DIST_L2, 5);
    cv::distanceTransform(barrier, barrier_distance, cv::DIST_L2, 5);
    const int min_area =
        std::max(4, static_cast<int>(std::lround(options.bay_min_area_deg2 * deg * deg)));
    const int max_area = static_cast<int>(width * height * options.bay_max_area_fraction);
    std::vector<std::pair<float, float>> bays; // center_y, bay area
    for (int label = 1; label < count; ++label) {
        const int area = stats.at<int>(label, cv::CC_STAT_AREA);
        if (area < min_area || area > max_area) {
            continue;
        }
        const int x = stats.at<int>(label, cv::CC_STAT_LEFT);
        const int y = stats.at<int>(label, cv::CC_STAT_TOP);
        const int w = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int h = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        const bool touch_left = x == 0;
        const bool touch_top = y == 0;
        const bool touch_right = x + w >= width;
        const bool touch_bottom = y + h >= height;
        bool valid = false;
        if (!touch_left && !touch_top && !touch_right && !touch_bottom) {
            valid = true; // enclosed hole
        } else if (touch_right && !touch_left && !touch_top && !touch_bottom) {
            valid = true; // right-open bay
        }
        if (!valid) {
            continue;
        }
        int contact = 0;
        double barrier_sum = 0.0;
        int barrier_count = 0;
        for (int yy = y; yy < y + h; ++yy) {
            for (int xx = x; xx < x + w; ++xx) {
                if (labels.at<int>(yy, xx) != label) {
                    continue;
                }
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = xx + dx;
                        const int ny = yy + dy;
                        if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                            continue;
                        }
                        if (barrier.at<uint8_t>(ny, nx) != 0) {
                            ++contact;
                            double local_barrier = 0.0;
                            const int radius = 3;
                            for (int oy = -radius; oy <= radius; ++oy) {
                                for (int ox = -radius; ox <= radius; ++ox) {
                                    const int bx = nx + ox;
                                    const int by = ny + oy;
                                    if (bx < 0 || by < 0 || bx >= width || by >= height) {
                                        continue;
                                    }
                                    if (barrier.at<uint8_t>(by, bx) != 0) {
                                        local_barrier =
                                            std::max(local_barrier,
                                                     2.0 * barrier_distance.at<float>(by, bx));
                                    }
                                }
                            }
                            barrier_sum += local_barrier;
                            ++barrier_count;
                            break;
                        }
                    }
                }
            }
        }
        const double perimeter = static_cast<double>(std::max(1, 2 * (w + h)));
        if (contact <= 0 || contact / perimeter < options.bay_min_contact_ratio ||
            barrier_count < options.bay_min_barrier_count) {
            continue;
        }
        double local_bay_thickness = 0.0;
        {
            double max_bay = 0.0;
            for (int yy = y; yy < y + h; ++yy) {
                for (int xx = x; xx < x + w; ++xx) {
                    if (labels.at<int>(yy, xx) == label) {
                        max_bay = std::max(max_bay, 2.0 * bay_distance.at<float>(yy, xx));
                    }
                }
            }
            local_bay_thickness = max_bay;
        }
        const double barrier_thickness = barrier_sum / static_cast<double>(barrier_count);
        if (!flag_bay_thickness_accepted(local_bay_thickness, barrier_thickness, deg, options)) {
            continue;
        }
        bays.emplace_back(static_cast<float>(centroids.at<double>(label, 1)),
                          static_cast<float>(area));
    }
    std::sort(bays.begin(), bays.end(),
              [](const auto& left, const auto& right) { return left.first < right.first; });
    result.count = std::min(2, static_cast<int>(bays.size()));
    return result;
}

bool flag_bay_thickness_accepted(double bay_thickness_px, double barrier_thickness_px, double deg,
                                 const StaffSymbolOptions::Flags& options) {
    if (deg <= 0.0 || bay_thickness_px <= 0.0 || barrier_thickness_px <= 0.0) {
        return false;
    }
    // 白区厚度按 deg 归一：真符尾钩间白区实测约 0.33–0.42deg（P deg17 与 deg30 一致）。
    // 不用 white/dark 厚度比值：dark 厚度是 2×distanceTransform 的局部最大，光栅化会随
    // 分辨率放大（deg17 0.28–0.32deg vs deg30 0.22–0.24deg），同一比值在高分辨率下
    // 反而把真符尾白区（1.55–1.61）拒掉。单位统一为 deg 后 P/V/任意缩放同一含义。
    const double bay_thickness_deg = bay_thickness_px / deg;
    return bay_thickness_deg >= options.bay_thickness_min_deg &&
           bay_thickness_deg <= options.bay_thickness_max_deg &&
           barrier_thickness_px >= std::max(1.0, options.min_barrier_thickness_deg * deg);
}

} // namespace aiaomr::measure::detail::staff
