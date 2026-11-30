#pragma once

// deskew/rotate：白底双三次旋转。
// correction_deg 与 estimate_skew_deg 返回值同一约定（正=逆时针）。

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// 旋转并扩成外接框；底色白（RGB 255）。零角度返回拷贝。
Result<common::Image> rotate_to_level(const common::Image& image, double correction_deg);

}  // namespace aiaomr::purify::detail
