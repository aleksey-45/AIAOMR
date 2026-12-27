#pragma once

// purify/system/apply：净化页产出后的收口——系统行识别（build_systems）与可选重排。
// 批量入口（V/S/P 直接调 purify(span)）整集处理；流式入口（P 的 purify_append）
// 只能逐页识别、不支持重排。契约见 docs/spec/purify_system_contract_spec.md。

#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// 对整集做系统行识别（plan 为有效 RowPlan，空=推断）；options.restack=true 时再重排成只含
// 乐谱行的新页（重排前原页只在 options.original_png_dir 非空时落盘，不进内存）。
// 重排成功时原页像素在最后一条 band 搬完后即释放（成功后不得再读 set.pages[...].image）。
// 显式 detect_systems=false 时不动 set；行识别失败只记 warning；RowPlan 歧义返回 kPurifyFailed。
Result<void> apply_system_layout(PurifiedSet& set, const common::RowPlan& plan,
                                 const PurifyOptions& options);

// 流式入口：只对刚追加的一页做系统行识别（first_index = 该页首条系统的 index），
// warnings 追加到调用方的 report。restack=true 返回 kPurifyFailed：重排需要全集的页边界。
Result<void> apply_system_layout_to_page(PurifiedPage& page, const common::RowPlan& plan,
                                         const PurifyOptions& options, int first_index,
                                         std::vector<PurifyWarning>& warnings);

}  // namespace aiaomr::purify::detail
