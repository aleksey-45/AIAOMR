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

// 输入顺序可信检测结果：按原输入顺序逐对相邻帧判断能否可靠拼上（系统带重叠/P2.5 合并
// 候选/帧级画面重叠），可靠对足够多时认为输入已按捕获顺序排列。
struct OrderedInputCheck {
    int pairs{0};
    int matched{0};
    bool ordered{false};
};

OrderedInputCheck check_input_order(std::span<const common::Image> images, double min_overlap);

// 行模式拼接：输出一页或多页（页高受 max_side_px 限制，行间留 kBandGapPx）。
// row_count 非空时回写打包出的唯一行数（调用方用于和旧路径行数比较、决定是否回退）。
StitchOutput stitch_systems_rows(std::span<const common::Image> images,
                                 std::span<const Mask> masks, const PurifyOptions& options,
                                 int* row_count = nullptr);

// 旧顺序路径输出是否仍含重复行（行身份：结构 + 内容 NCC + 号行 NCC）。
// 入口分派用它替代“行数差阈值”的双跑猜测：无重复则直接保持旧输出。
bool has_duplicate_output_rows(const StitchOutput& output);

}  // namespace aiaomr::purify::detail
