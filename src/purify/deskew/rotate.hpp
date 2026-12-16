#pragma once

// deskew/rotate：白底双三次旋转。
// correction_deg 与 estimate_skew_deg 返回值同一约定（正=逆时针）。

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// 旋转并扩成外接框；底色白（RGB 255）。零角度返回拷贝。
Result<common::Image> rotate_to_level(const common::Image& image, double correction_deg);

// 用与 rotate_to_level 相同的仿射变换旋转页面 mask（最近邻；画布外 0=无证据）。
// width/height 是 mask 对应的原图尺寸；mask 为空或尺寸不符时返回同外接框尺寸的全 0 mask。
Result<Mask> rotate_mask_to_level(const Mask& mask, int width, int height, double correction_deg);

}  // namespace aiaomr::purify::detail
