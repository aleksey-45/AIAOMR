#pragma once

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

// 附点休止：只在已检出休止字形的**右侧**找小圆点；不整格扫描。
// 只允许 src/measure/staff/ 内 include。

namespace aiaomr::measure::detail::staff {

void detect_rest_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                      std::vector<StaffRest>& rests);

}  // namespace aiaomr::measure::detail::staff
