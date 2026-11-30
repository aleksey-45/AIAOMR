#pragma once

// 跨层测试共享断言：warning code 查找。兼容 vector<XxxWarning> 与带 .warnings 的结果类型。
#include <string>
#include <string_view>

namespace aiaomr::test_support {

template <typename Warnings>
bool has_warning_code(const Warnings& warnings, std::string_view code) {
    for (const auto& warning : warnings) {
        if (warning.code == code) {
            return true;
        }
    }
    return false;
}

template <typename Result>
bool result_has_warning(const Result& result, std::string_view code) {
    return has_warning_code(result.warnings, code);
}

}  // namespace aiaomr::test_support
