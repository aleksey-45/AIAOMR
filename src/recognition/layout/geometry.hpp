#pragma once

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition::internal {

// 粗略估计页面里最小 TAB 弦组块的高度（原图 px）：优先 TAB（弦距更大的那组横线），
// 页面上没有 TAB 时回退到五线谱块高。估不出返回 0，调用方保持原缩放策略。
// 只做行投影 + 块划分，不追求精确分割；用于给下游一个“字形已经太小”的下限。
int estimate_min_tab_band_px(const common::Image& image);

}  // namespace aiaomr::recognition::internal
