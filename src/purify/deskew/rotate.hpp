#pragma once

// deskew/rotate：白底双三次旋转；mask 用最近邻同步。
// correction_deg 与 estimate_skew_deg 返回值同一约定（正=逆时针）。

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// 旋转并扩成外接框；底色白（RGB 255）。零角度返回拷贝。
Result<common::Image> rotate_to_level(const common::Image& image, double correction_deg);

// 与 rotate_to_level 同一变换；输出尺寸由 mask 尺寸算出的旋转外接框决定。
Result<Mask> rotate_mask_nearest(const Mask& mask, double correction_deg);

}  // namespace aiaomr::purify::detail
