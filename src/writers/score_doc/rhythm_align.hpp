#pragma once

// writers/score_doc 内部：TAB 列 ↔ staff 节奏事件的保序一对一对齐（单调 DP）。
// 只在 score_doc 内使用。

#include <vector>

#include "rhythm_internal.hpp"

namespace aiaomr::writers::detail {

// 匹配容差（px）：0.75deg 比旧的 0.5deg 更宽容，减少“数字没符头”的漏配。
double align_tolerance(double deg);

// 只决定“列属于哪个 staff 事件”，不产生任何时值；-1 = 未命中。
std::vector<int> align_columns(const std::vector<RhythmEvent>& events,
                               const std::vector<double>& column_x, double tolerance);

} // namespace aiaomr::writers::detail
