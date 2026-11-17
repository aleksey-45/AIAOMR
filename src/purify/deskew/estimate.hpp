#pragma once

// deskew/estimate：估计让页面水平所需的旋转角（deg）。
// 做法：缩略图二值化后，在 ±max_deg 内做“剪切行投影”打分，取投影最集中的角度；
// 分辨率 0.01°，不使用 SIFT/ORB 等版本敏感特征。

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// 返回可直接传给 rotate_to_level 的修正角（正=逆时针）。
// 图像无效返回 E_IMAGE_INVALID；无法可靠估计（空白/内容太少/提升不显著）返回 0.0。
Result<double> estimate_skew_deg(const common::Image& image, double max_deg);

}  // namespace aiaomr::purify::detail
