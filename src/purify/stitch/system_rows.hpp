#pragma once

// stitch/system_rows：V 视频截图的“行模式”拼接——逐帧切出系统行（完整行 + 跨帧 partial
// 上下合并）、跨帧内容去重，再重新打包成页；行顺序不保证（skeleton 会按印刷小节号排序）。
// 与旧顺序路径（system.cpp 的 stitch_systems_ordered）并列，由 system.cpp 的
// stitch_systems 按“输入顺序是否可信”分派。

#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "overlap.hpp"
#include "system.hpp"
#include "system_internal.hpp"

namespace aiaomr::purify::detail {

// 行模式拼接：输出一页或多页（页高受 page_max_side_px 限制，行间留 kBandGapPx）。
// row_count 非空时回写打包出的唯一行数（调用方用于和旧路径行数比较、决定是否回退）。
StitchOutput stitch_systems_rows(std::span<const common::Image> images,
                                 std::span<const Mask> masks, const PurifyOptions& options,
                                 int* row_count = nullptr);


}  // namespace aiaomr::purify::detail
