#include "aiaomr/measure/api.hpp"

#include <string>
#include <utility>

// measure 的 top-level 阈值已内聚为算法常量；[measure] 段只允许 rests 子段（[measure.rests]
// 由 load_rest_options 读取并校验）。本 loader 校验 [measure] 顶层键：缺段/缺键合法；
// 未知键/非 table 返回 E_CONFIG_ERROR，不静默回退。

namespace aiaomr::measure {
namespace {

const char* json_kind(const common::Json& value) {
    if (value.is_object()) {
        return "table";
    }
    if (value.is_array()) {
        return "array";
    }
    if (value.is_string()) {
        return "string";
    }
    if (value.is_boolean()) {
        return "boolean";
    }
    if (value.is_number()) {
        return "number";
    }
    return "null";
}

common::Result<void> validate_measure_section(const common::Json& config) {
    if (!config.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError, "config root must be a table");
    }
    if (!config.contains("measure")) {
        return {};
    }
    const common::Json& table = config["measure"];
    if (!table.is_object()) {
        std::string message = "config measure: expected table, got ";
        message += json_kind(table);
        return common::make_error(common::ErrorCode::kConfigError, std::move(message));
    }
    for (const auto& [key, value] : table.items()) {
        if (key != "rests") {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "unknown config key: measure." + key);
        }
        if (!value.is_object()) {
            std::string message = "config measure.rests: expected table, got ";
            message += json_kind(value);
            return common::make_error(common::ErrorCode::kConfigError, std::move(message));
        }
    }
    return {};
}

} // namespace

Result<ReadOptions> load_options(const common::Json& config) {
    if (auto valid = validate_measure_section(config); !valid) {
        return valid.error();
    }
    // 读取阈值已内聚为算法常量；[measure] 段只保留 rests 子段（由 load_rest_options 读取）。
    return ReadOptions{};
}

}  // namespace aiaomr::measure
