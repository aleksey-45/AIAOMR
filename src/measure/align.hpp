#pragma once

// TAB 数字块 × 五线谱事件对齐（M3d，计划 §4.3）：按 x 最近匹配，容差 align.tolerance_deg；
// 一个事件可挂多个块（和弦/多弦）。判不准返回 conflict（整格 abstain align_conflict，不猜）：
// 块落到休止事件、一个块有多个候选、音符事件没有块、块不可读。未对齐的可读块是装饰/技巧记号，
// 只进 evidence，不产 Note。复用 tab_digits/rhythm 的检测结果，不重扫图。
// 内部头，只允许 src/measure/ 内 include。

#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "rhythm.hpp"
#include "tab_digits.hpp"

namespace aiaomr::measure::detail {

// 一个 onset（= 一个 RhythmEvent）与挂在它上面的 TAB 数字块；rest 事件的 blocks 为空。
struct AlignedOnset {
    const RhythmEvent* event{nullptr};
    std::vector<const TabBlock*> blocks;
};

struct AlignResult {
    std::vector<AlignedOnset> onsets;  // 与输入 events 同序（x 升序）
    std::vector<Evidence> evidence;    // 未对齐的装饰块（带 overlay 标签）
    std::string conflict;              // 非空 = 本格弃权 align_conflict 的诊断细节
};

AlignResult align_onsets(const std::vector<RhythmEvent>& events,
                         const std::vector<TabBlock>& blocks, double deg,
                         const MeasureThresholds& thresholds);

}  // namespace aiaomr::measure::detail
