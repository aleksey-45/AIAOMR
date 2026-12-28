#pragma once

// P 类流程：单页/多页净化。
#include <span>

#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// P 的尺度归一化在页内完成（实测 staff 线距 → 20–30deg），不依赖 recognition 的 TAB 弦距估计。
Result<PurifiedSet> purify_pages(std::span<const common::Image> frames,
                                 const PurifyOptions& options, const common::RowPlan& plan);

// 流式单页：P 类逐页独立（无跨页状态），把一页结果直接累加进 sink。
// 帧序号取自 sink.report.input_frames，source_id 与批量路径同口径。
Result<void> append_clean_page(PurifiedSet& sink, common::Image frame,
                               const PurifyOptions& options, const common::RowPlan& plan);

}  // namespace aiaomr::purify::detail
