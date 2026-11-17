#pragma once

// stitch/order：帧序估计与相邻去重。
// 帧序用相邻帧重叠带 NCC 构造有向分数图，再贪心取最大重叠链；同分/歧义按原顺序。

#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

struct FrameOrderResult {
    std::vector<int> order;     // 输入下标序列（自上而下）
    int dropped_frames{0};
    bool ambiguous{false};
    std::vector<PurifyWarning> warnings;
};

// reorder=false 时保持输入顺序（S 的段序已知），只做相邻去重。
FrameOrderResult order_and_dedupe(std::span<const common::Image> images,
                                  const PurifyOptions& options, bool reorder);

}  // namespace aiaomr::purify::detail
