#include "beam_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::staff {

bool fit_line(const std::vector<std::pair<double, double>>& points, double& a, double& b) {
    if (points.size() < 2) {
        return false;
    }
    double sum_x = 0.0;
    double sum_y = 0.0;
    for (const auto& point : points) {
        sum_x += point.first;
        sum_y += point.second;
    }
    const double mean_x = sum_x / static_cast<double>(points.size());
    const double mean_y = sum_y / static_cast<double>(points.size());
    double cov = 0.0;
    double var = 0.0;
    for (const auto& point : points) {
        const double dx = point.first - mean_x;
        cov += dx * (point.second - mean_y);
        var += dx * dx;
    }
    if (var <= 1e-9) {
        return false;
    }
    a = cov / var;
    b = mean_y - a * mean_x;
    return true;
}

double polygon_ink_coverage(const cv::Mat& binary, const std::array<common::PointF, 4>& quad,
                            double min_column_coverage, double min_column_fraction) {
    std::vector<cv::Point> points;
    points.reserve(quad.size());
    for (const common::PointF& point : quad) {
        points.emplace_back(static_cast<int>(std::lround(point.x)),
                            static_cast<int>(std::lround(point.y)));
    }
    cv::Mat mask = cv::Mat::zeros(binary.size(), CV_8U);
    cv::fillConvexPoly(mask, points, cv::Scalar(255), cv::LINE_8);
    const int mask_area = cv::countNonZero(mask);
    if (mask_area <= 0) {
        return 0.0;
    }
    cv::Mat ink;
    cv::bitwise_and(binary, mask, ink);
    const double coverage =
        static_cast<double>(cv::countNonZero(ink)) / static_cast<double>(mask_area);

    int columns = 0;
    int good_columns = 0;
    const int x0 = std::max(0, std::min(points[0].x, points[3].x));
    const int x1 = std::min(binary.cols - 1, std::max(points[1].x, points[2].x));
    for (int x = x0; x <= x1; ++x) {
        const cv::Mat mask_column = mask.col(x);
        const int column_area = cv::countNonZero(mask_column);
        if (column_area <= 0) {
            continue;
        }
        ++columns;
        const cv::Mat ink_column = ink.col(x);
        if (static_cast<double>(cv::countNonZero(ink_column)) /
                static_cast<double>(column_area) >=
            min_column_coverage) {
            ++good_columns;
        }
    }
    if (columns == 0 ||
        static_cast<double>(good_columns) / static_cast<double>(columns) < min_column_fraction) {
        return 0.0;
    }
    return coverage;
}

}  // namespace aiaomr::measure::detail::staff
