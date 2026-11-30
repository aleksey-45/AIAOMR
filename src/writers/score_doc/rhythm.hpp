#pragma once

// writers/score_doc：从 staff 符号（符头/符干/梁/符尾/附点/连音）与休止推导真实时值，
// 再把 TAB 列按 x 对齐到节奏事件上。只在 writers/score_doc/ 内使用。

#include <map>
#include <string>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::writers::detail {

struct RhythmBuild {
    // key = 显示格 index；value = 该格的小节内 beats（多小节休止只放整小节休止）。
    std::map<int, std::vector<Beat>> beats_by_display;
    std::vector<std::string> warnings;
    std::vector<LossyReason> lossy_reasons;
    // 逐小节对齐诊断（TAB 列 → staff 事件 / 补写 / 丢弃）。
    std::vector<MeasureAlignment> alignment;
};

// 不猜：只对有 staff 符号证据的音/休止产出 beat；判不出的时值直接不产 beat，
// 由写层按 empty_measure/duration_sum_mismatch 标 lossy。
RhythmBuild build_rhythm(const skeleton::SkeletonResult& skeleton,
                         const measure::MeasureResult& measures,
                         const std::vector<measure::StaffSymbols>& staff_symbols);

} // namespace aiaomr::writers::detail
