#pragma once

// CLI 内部：单格读失败的统一记录（warning + stderr 前缀）。只允许 src/cli/ 内 include。
#include <iostream>
#include <string_view>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::cli {

// warnings=nullptr 表示该失败按现有契约不写进 measure.json（如 measure 整格读失败），
// 只保留 stderr 可见性，避免为统一文案改变 dump 字节。
inline void report_cell_failure(std::vector<measure::Warning>* warnings,
                                const char* warning_code, std::string_view stage, int cell,
                                const common::Error& error) {
    if (warnings != nullptr) {
        warnings->push_back({warning_code, error.message, std::nullopt});
    }
    std::cerr << "aiaomr: " << stage << ": cell " << cell << ": "
              << common::error_code_name(error.code) << ": " << error.message << "\n";
}

}  // namespace aiaomr::cli
