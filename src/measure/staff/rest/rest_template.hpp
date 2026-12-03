#pragma once

#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure::detail::rest {

struct RestGlyphTemplate {
    int width{0};
    int height{0};
    const char* const* rows{nullptr};
};

// 八分休止真实字形模板（deg=17 基础尺寸）；用于把小节内临时记号候选与休止字形区分。
const RestGlyphTemplate& eighth_rest_glyph();

// 临时模板路径：quarter 在 middle_line 居中搜、eighth 在 second_lowest_line 贴线搜
// （16/32 的 lowest_line 派生待做）。模板已擦“纯谱线像素”；匹配目标保留谱线。
// symbols 只用于屏蔽 notehead/stem/beam，flags 不屏蔽。
std::vector<StaffRest> match_rest_templates(const skeleton::MeasureCrop& crop,
                                            const StaffSymbols* symbols);

// 把模板找到的四/八分并入 rests：同位置同类型替换、同位置其它类型不重复添加，
// 全/二与其它结构法结果保持原样。
void merge_template_rests(std::vector<StaffRest>& rests, const skeleton::MeasureCrop& crop,
                          const StaffSymbols* symbols);

}  // namespace aiaomr::measure::detail::rest
