#pragma once

// normalize/denoise：3x3 中值去噪（可配置关闭）；不做锐化/二值化/缩放。

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

// 就地 3x3 中值；3 通道/灰度都支持，边界复制。
void median_denoise(common::Image& image);

}  // namespace aiaomr::purify::detail
