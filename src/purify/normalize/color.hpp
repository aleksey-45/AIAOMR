#pragma once

// normalize/color：校验并统一为 RGB 8-bit；不做二值化、不做缩放。

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// 校验通道/尺寸后统一成 RGB（灰度复制为 3 通道）。失败返回 E_IMAGE_INVALID。
Result<common::Image> normalize_color(const common::Image& image);

}  // namespace aiaomr::purify::detail
