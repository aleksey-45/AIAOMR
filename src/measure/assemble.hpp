#pragma once

// 逐拍装配与自洽（M3d，计划 §4.4）：对齐后的 onset → Beat/Note。
// tick 取 rhythm 的 onset_tick、duration 取 rhythm 的 duration_ticks；同 onset 多块 = 一个 Beat
// 多 Note（按弦号升序）；`tied` 块 → tie_in，并回填本小节内同弦同品前一个音的 tie_out
// （找不到 = 跨小节 tie，保持 tie_in）。判不准（小节时值不合拍号 / 同 onset 同弦重复 /
// 品位越界）→ abstain 原因码，不猜。证据直接取 rhythm 已产出的 head/stem/rest/beam/dot 框
// （带 overlay 标签），不重扫图。内部头，只允许 src/measure/ 内 include。

#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "align.hpp"

namespace aiaomr::measure::detail {

struct AssembleResult {
    std::vector<Beat> beats;
    std::vector<Evidence> evidence;  // rhythm 几何证据（kind/label 供 dump/review 直接画）
    std::string abstain;             // 非空 = 本格弃权原因码
    std::string detail;              // 弃权诊断细节（写 warning，不参与判定）
};

AssembleResult assemble_measure(const std::vector<AlignedOnset>& onsets,
                                std::vector<Evidence> rhythm_evidence,
                                const MeasureContext& context,
                                const MeasureThresholds& thresholds);

}  // namespace aiaomr::measure::detail
