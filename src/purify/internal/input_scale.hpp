#pragma once

// 输入尺度估计（task-82/86）：P/V 共用；供 p_flow 做 P 尺度归一化。
#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

// 估计页面谱线间距 px（deg）；无效返回 0。
double estimate_staff_spacing_px(const common::Image& image);

}  // namespace aiaomr::purify::detail
