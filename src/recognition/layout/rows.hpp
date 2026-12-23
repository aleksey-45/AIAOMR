#pragma once

// 行序列校验：长度 0..8，保留顺序，只提示相邻重复（不自动去重）。

#include <string>
#include <vector>

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition::internal {

inline constexpr std::size_t kMaxRows = 8;

// 返回 warnings（相邻重复 kind）；超过上限返回 E_VLM_SCHEMA。
Result<std::vector<std::string>> validate_rows(const std::vector<RowKind>& rows);

// per-system rows（新 grammar/row_plan）：上限 common::kMaxRowsPerSystem；旧 flat validate_rows
// 保持 8。
Result<std::vector<std::string>> validate_system_rows(const std::vector<RowKind>& rows);

} // namespace aiaomr::recognition::internal
