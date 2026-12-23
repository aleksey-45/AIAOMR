#pragma once

// assemble/layout 内部（T18B-Consumer）：把 T17 per-row StaffRowSymbols 接进 canonical track。

#include <map>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::assemble::detail {

// 对非目标 kept staff 行（target=false；含 target 轨的额外 staff）：
// - per-row clef/key 传播（explicit/known 才更新，否则继承；不读 global meta）→ 更新 Staff
//   初始/变化与 StaffMeasure effective clef/key；
// - 用 row.symbols（row-local）+ row.rests（crop.image 帧）经 staff-only rhythm（无 TAB）生成
//   beats/slurs/pitch；written pitch = 谱面 pitch，不写 tab/string/fret；tie/slide 按写谱音高；
// - target row 仍以 T16/T18B 目标链为准；缺席行/无行清 tie 链、保留 present 占位。
// 不把非目标行诊断并入 LayoutResult（保持 target-only warnings/lossy 不变）；多轨 lossy 由
// T19D/selected validate 处理。
common::Result<void>
apply_staff_rows(const skeleton::SkeletonResult& skeleton,
                 const std::vector<measure::StaffRowSymbols>& staff_rows,
                 const std::map<int, const measure::MeasureData*>& data_by_index,
                 ScoreDocument& document);

} // namespace aiaomr::assemble::detail
