#pragma once

// measure 内部共用图像原语：灰度化 / Otsu 阈值与墨图 / 强+弱墨 hysteresis。
// 只放无业务判据的像素运算；staff、rest、audit 共用这一份，禁止再各写一套。

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"

namespace aiaomr::measure::detail {

cv::Mat to_gray(const common::Image& image);

// Otsu 阈值（OpenCV 约定，0..255；空图返回 0）。默认约定 gray <= otsu 为墨；
// rest 带内历史边界显式 +1，见 rest_candidates.cpp（A/B 保持不变）。
int otsu_threshold(const cv::Mat& gray);

// 按显式阈值生成墨图（255 = 墨，gray <= threshold）。
cv::Mat ink_mask(const cv::Mat& gray, int threshold);

// 同一张灰度图只算一次 Otsu，同时得到 Otsu 墨图与 hysteresis 墨图：
// ink_full: gray <= otsu；ink_rich: 强墨（同 otsu）+ 与强墨 8 连通的弱墨
// （gray <= otsu + weak_ratio*(255-otsu)）。实扫/视频帧的抗锯齿边靠后者补回。
struct InkMasks {
    cv::Mat gray;
    cv::Mat ink_full;
    cv::Mat ink_rich;
};
InkMasks make_ink_masks(const cv::Mat& gray, double weak_ratio = 0.4);

}  // namespace aiaomr::measure::detail
