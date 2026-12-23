#pragma once

// T14 cut 入口：对一页的 systems 做行归属/切割（仅 multi-staff：>=2 个 staff 行），填
// RowLine.crop / ScoreSystem.shared_barlines，并在所有 system 上把 kDrop 行从
// ScoreSystem.rows 移除（kept 行顺序/元数据/净化页坐标 lines 不变；mark_rows 重映射）。
// legacy 1 staff(+TAB) 不做 ownership、crop 保持 nullopt（行为与旧路径一致）。
// 契约：multi-staff 下 kept staff/TAB 行有 crop；kept kNumber（mark_rows）保持 nullopt，
// 它不是音乐行，调用方不得把它算进 all_cropped 或空白切分（其 ink 为 decoration）。

#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

void cut_row_ownership(PurifiedPage& page);

} // namespace aiaomr::purify::detail
