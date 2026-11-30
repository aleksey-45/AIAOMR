#pragma once

// measure 内部共用图像原语：灰度化 / Otsu 反相二值 / 强+弱墨 hysteresis。
// 只放无业务判据的像素运算；staff 与 audit 共用这一份，禁止再各写一套。

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"

namespace aiaomr::measure::detail {

cv::Mat to_gray(const common::Image& image);

// Otsu 反相二值：255 = 墨。
cv::Mat binary_ink(const cv::Mat& gray);

// Otsu 强墨 + 与强墨 8 连通的弱墨（hysteresis）：实扫/视频帧的笔画边缘是抗锯齿灰，
// 单用 Otsu 会把边缘切掉。ratio 由调用方显式给出（旧调用点用 0.4）。
cv::Mat binary_ink_hysteresis(const cv::Mat& gray, double weak_ratio);

}  // namespace aiaomr::measure::detail
