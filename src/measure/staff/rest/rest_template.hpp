#pragma once

#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../internal/rest_glyph.hpp"

namespace aiaomr::measure::detail::rest {

// 临时模板路径：quarter 在 middle_line 居中搜、eighth 在 second_lowest_line 贴线搜
// （16/32 的 lowest_line 派生待做）。模板已擦“纯谱线像素”；匹配目标保留谱线。
// symbols 只用于屏蔽 notehead/stem/beam，flags 不屏蔽。
// trace 非空时收集模板 gate/rescue 评估（B6 只观测）；accepted 由 merge_template_rests 回填。
struct TemplatedRest {
    StaffRest rest;
    std::vector<int> trace_indexes; // 归属该休止的 trace 下标（只观测；全量合并后回填 accepted）
};
std::vector<TemplatedRest> match_rest_templates(const skeleton::MeasureInput& crop,
                                                const StaffSymbols* symbols,
                                                std::vector<DecisionTrace>* trace);

// 把模板找到的四/八分并入 rests：同位置同类型替换、同位置其它类型不重复添加，
// 全/二与其它结构法结果保持原样。替换/阻断另写 override trace（B6 只观测）。
void merge_template_rests(std::vector<StaffRest>& rests, const skeleton::MeasureInput& crop,
                          const StaffSymbols* symbols, std::vector<DecisionTrace>* trace);

} // namespace aiaomr::measure::detail::rest
