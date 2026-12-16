#pragma once

// RestKind 到导出名称的纯值映射（rests.json / annotations.rests 共用）；不含候选或判定。
// 判定与候选仍在 staff.rest；这里供 shared/evidence 只读使用，避免 evidence include 生产者内部头。

#include <cstddef>
#include <iterator>
#include <string>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::rest {

inline std::string kind_name(RestKind kind) {
    static const char* const kNames[] = {"whole", "half", "quarter", "8th", "16th", "32nd", "64th"};
    const auto index = static_cast<std::size_t>(kind);
    if (kind == RestKind::kUnknown || index >= std::size(kNames)) {
        return "unknown";
    }
    return kNames[index];
}

} // namespace aiaomr::measure::detail::rest
