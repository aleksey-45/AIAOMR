#pragma once

#include <array>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"

namespace aiaomr::measure::detail::staff {

// 对 (x,y) 点做最小二乘直线拟合。点数不足或 x 方差为 0 时返回 false。
bool fit_line(const std::vector<std::pair<double, double>>& points, double& a, double& b);

// 平行四边形 mask 内的墨迹覆盖率；逐列覆盖率不达标时返回 0。
double polygon_ink_coverage(const cv::Mat& binary, const std::array<common::PointF, 4>& quad,
                            double min_column_coverage, double min_column_fraction);

}  // namespace aiaomr::measure::detail::staff
