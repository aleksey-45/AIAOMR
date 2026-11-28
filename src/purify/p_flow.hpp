#pragma once

// P 类流程：单页/多页净化。
#include <span>

#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// tab_band_px：recognition 粗估的最小 TAB 弦组块高度（原图 px，0=未知）；
// 与 options.target_tab_band_px 一起决定是否进一步降采样。
Result<PurifiedSet> purify_pages(std::span<const common::Image> frames,
                                 const PurifyOptions& options, int tab_band_px);

// 流式单页：P 类逐页独立（无跨页状态），把一页结果直接累加进 sink。
// 帧序号取自 sink.report.input_frames，source_id 与批量路径同口径。
Result<void> append_clean_page(PurifiedSet& sink, const common::Image& frame,
                               const PurifyOptions& options, int tab_band_px);

}  // namespace aiaomr::purify::detail
