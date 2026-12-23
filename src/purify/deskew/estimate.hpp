#pragma once

// deskew/estimate：估计让页面水平所需的旋转角（deg）。
// 做法：缩略图二值化后，在 ±max_deg 内做“剪切行投影”打分，取投影最集中的角度；
// 分辨率 0.01°，不使用 SIFT/ORB 等版本敏感特征。

#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "../internal/image_ops.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// 返回可直接传给 rotate_to_level 的修正角（正=逆时针）。
// 图像无效返回 E_IMAGE_INVALID；无法可靠估计（空白/内容太少/提升不显著）返回 0.0。
Result<double> estimate_skew_deg(const common::Image& image, double max_deg);

// 用已算好的整页灰度估角：P 路径在几何测量/去斜阶段已有同一份 to_gray(working) 时复用，
// 结果与 estimate_skew_deg 相同。
Result<double> estimate_skew_deg_from_gray(const GrayImage& full_gray, double max_deg);

// 多阈值倾斜候选：按 thresholds 顺序用显式二值阈值（gray < threshold 为墨）各估一次，
// 只返回可靠的非零修正角（同一角只留首次）。供 P 几何失败后的救回路径使用：
// 单靠 Otsu 在淡线扫描页上会把墨迹阈值压到线芯，估角可能落在错误的投影峰上。
// 图像无效返回 E_IMAGE_INVALID；没有可靠候选返回空列表。
Result<std::vector<double>> estimate_skew_candidates(const common::Image& image, double max_deg,
                                                     std::span<const int> thresholds);

}  // namespace aiaomr::purify::detail
