#pragma once

// common/glyph_match 内部共享（不对外公开）：计数大字软模板记录与访问器。
// 数据与解码在 digit_templates.cpp；printed_digit_matcher.cpp 消费。
// 独立内部头，只允许 src/common/glyph_match/ 内 include。

#include <vector>

#include "aiaomr/common/glyph_match/glyph_match.hpp"

namespace aiaomr::common::glyph_match::detail {

// 计数大字软模板：灰度画布 + 预算范数 + 孔洞先验。
struct CountSoftTemplate {
    int digit{-1};
    DigitCanvas soft{};
    float norm{0.0f};
    int holes{0};
    float hole_centroid{-1.0f};
};

const std::vector<CountSoftTemplate>& count_soft_templates();
const CountSoftTemplate* find_count_soft_template(int digit);

} // namespace aiaomr::common::glyph_match::detail
