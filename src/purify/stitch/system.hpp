#pragma once

// stitch/system：V 视频截图的“系统带级”拼接。
// 先用水平长线找每个系统（五线+TAB + 上方印刷号），再按系统带做 NCC 对齐；
// 相邻帧重复的系统带直接丢弃，不再依赖整帧边缘重叠。只服务 V，默认关闭。

#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "../internal/system_band.hpp"
#include "overlap.hpp"

namespace aiaomr::purify::detail {

// SystemBand 值类型在 ../internal/system_band.hpp：system 检测器共用它，这里继续对外暴露。
// 系统带级拼接：输入已按时间顺序的 V 帧（同宽），输出一页或多页。
// 检测失败（<2 个系统）返回空 pages，调用方回退到 stitch_sequence。
StitchOutput stitch_systems(std::span<const common::Image> images,
                            std::span<const Mask> masks, const PurifyOptions& options);

// 行模式拼接：输出一页或多页（页高受 page_max_side_px 限制，行间留 kBandGapPx）。
// row_count 非空时回写打包出的唯一行数（调用方用于和旧路径行数比较、决定是否回退）。
StitchOutput stitch_systems_rows(std::span<const common::Image> images, std::span<const Mask> masks,
                                 const PurifyOptions& options, int* row_count = nullptr);

}  // namespace aiaomr::purify::detail
