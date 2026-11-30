#pragma once

// writers/score_doc：用 TAB 列 + 拍号拍网格填 Measure.beats（近似节奏；真实节奏层后续接入）。
// 只在 writers/score_doc/ 内使用。

#include "aiaomr/measure/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::writers::detail {

// 音高/是否有音来自 TAB；时值按拍号网格量化。列数无法落到标准时值网格时返回 false。
bool fill_tab_beats(Measure& measure, const measure::MeasureData& data);

// 明确休止/多小节展开：按拍号填整拍或整小节休止。
void fill_rest_beats(Measure& measure);

} // namespace aiaomr::writers::detail
