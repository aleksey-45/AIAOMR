#pragma once

// writers/gp5 内部：GP5 可表示范围校验（模型不变量由 assemble::validate_score 负责）。
// 只在 writers/gp5 与 writers/api.cpp 内使用。

#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"

namespace aiaomr::writers::detail {

// 返回 GP5 可表示范围之外的错误；空 = 可编码。文案与原 validate 保持一致。
std::vector<std::string> validate_gp5_format(const assemble::ScoreDocument& document);

} // namespace aiaomr::writers::detail
