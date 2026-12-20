#include "aiaomr/measure/api.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

// [measure.rests] -> RestOptions。缺段/缺键回退默认值；未知键/坏类型返回
// E_CONFIG_ERROR，不静默回退。每个键在 configs/measure.toml 里都有注释；本文件是
// [measure.rests] 全局键的唯一清单与校验器（休止不再有按类型的配置槽位）。

namespace aiaomr::measure {
namespace {

struct KeySpec {
    std::string_view key;
};

const std::array<KeySpec, 9> kGlobalKeys{{
    {"band_pad_deg"},
    {"merge_overlap"},
    {"merge_gap_deg"},
    {"min_area_deg2"},
    {"min_width_deg"},
    {"max_width_deg"},
    {"min_height_deg"},
    {"max_height_deg"},
    {"tab_pad_deg"},
}};
std::string_view actual_name(const common::Json& value) {
    if (value.is_boolean()) {
        return "boolean";
    }
    if (value.is_number_integer()) {
        return "integer";
    }
    if (value.is_number_float()) {
        return "number";
    }
    if (value.is_string()) {
        return "string";
    }
    if (value.is_array()) {
        return "array";
    }
    if (value.is_object()) {
        return "table";
    }
    return "null";
}

template <std::size_t N>
const KeySpec* find_key(const std::array<KeySpec, N>& keys, std::string_view name) {
    for (const KeySpec& candidate : keys) {
        if (candidate.key == name) {
            return &candidate;
        }
    }
    return nullptr;
}

common::Result<void> check_value(const common::Json& value, const std::string& path) {
    if (value.is_number()) {
        return {};
    }
    return common::make_error(common::ErrorCode::kConfigError, "config " + path +
                                                                   ": expected number, got " +
                                                                   std::string(actual_name(value)));
}

common::Result<void> validate_rest_config(const common::Json& config) {
    if (!config.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError, "config root must be a table");
    }
    if (!config.contains("measure")) {
        return {};
    }
    const common::Json& measure = config["measure"];
    if (!measure.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError,
                                  "config measure: expected table, got " +
                                      std::string(actual_name(measure)));
    }
    for (const auto& [key, value] : measure.items()) {
        if (key != "rests") {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "unknown config key: measure." + key);
        }
        if (!value.is_object()) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "config measure.rests: expected table, got " +
                                          std::string(actual_name(value)));
        }
    }
    if (!measure.contains("rests")) {
        return {};
    }
    const common::Json& table = measure["rests"];
    for (const auto& [key, value] : table.items()) {
        const std::string path = "measure.rests." + key;
        const KeySpec* spec = find_key(kGlobalKeys, key);
        if (spec == nullptr) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "unknown config key: " + path);
        }
        if (auto valid = check_value(value, path); !valid) {
            return valid;
        }
    }
    return {};
}

const common::Json* rests_table(const common::Json& config) {
    if (!config.is_object() || !config.contains("measure")) {
        return nullptr;
    }
    const common::Json& measure = config["measure"];
    if (!measure.is_object() || !measure.contains("rests")) {
        return nullptr;
    }
    const common::Json& rests = measure["rests"];
    return rests.is_object() ? &rests : nullptr;
}

} // namespace

Result<RestOptions> load_rest_options(const common::Json& config) {
    if (auto valid = validate_rest_config(config); !valid) {
        return valid.error();
    }
    RestOptions options;
    const common::Json* table = rests_table(config);
    if (table == nullptr) {
        return options;
    }

    RestThresholds::Global& global = options.thresholds.global;
    global.band_pad_deg = common::json_value<double>(*table, "band_pad_deg", global.band_pad_deg);
    global.merge_overlap =
        common::json_value<double>(*table, "merge_overlap", global.merge_overlap);
    global.merge_gap_deg =
        common::json_value<double>(*table, "merge_gap_deg", global.merge_gap_deg);
    global.min_area_deg2 =
        common::json_value<double>(*table, "min_area_deg2", global.min_area_deg2);
    global.min_width_deg =
        common::json_value<double>(*table, "min_width_deg", global.min_width_deg);
    global.max_width_deg =
        common::json_value<double>(*table, "max_width_deg", global.max_width_deg);
    global.min_height_deg =
        common::json_value<double>(*table, "min_height_deg", global.min_height_deg);
    global.max_height_deg =
        common::json_value<double>(*table, "max_height_deg", global.max_height_deg);
    global.tab_pad_deg = common::json_value<double>(*table, "tab_pad_deg", global.tab_pad_deg);

    return options;
}

} // namespace aiaomr::measure
