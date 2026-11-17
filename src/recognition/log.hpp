#pragma once

// recognition 内部日志：一律走 stderr，只写摘要，不写 key/完整 prompt/完整响应。

#include <iostream>
#include <string_view>

namespace aiaomr::recognition::internal {

inline void log_warning(std::string_view message) {
    std::cerr << "[recognition] warning: " << message << "\n";
}

inline void log_info(std::string_view message) {
    std::cerr << "[recognition] " << message << "\n";
}

}  // namespace aiaomr::recognition::internal
