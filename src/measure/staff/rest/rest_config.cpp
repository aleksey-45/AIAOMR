#include "aiaomr/measure/api.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

// [measure.rests] -> RestOptions。缺段/缺键回退默认值；未知键/坏类型/未知休止类型返回
// E_CONFIG_ERROR，不静默回退。每个键在 configs/measure.toml 里都有注释；每类 types.<kind>
// 的字段与 RestTypeSpec 一一对应。本文件是 [measure.rests]/types 键的唯一清单与校验器。

namespace aiaomr::measure {
namespace {

enum class ValueType { kDouble, kInt };

struct KeySpec {
    std::string_view key;
    ValueType type;
};

const std::array<KeySpec, 9> kGlobalKeys{{
    {"band_pad_deg", ValueType::kDouble},
    {"merge_overlap", ValueType::kDouble},
    {"merge_gap_deg", ValueType::kDouble},
    {"min_area_deg2", ValueType::kDouble},
    {"min_width_deg", ValueType::kDouble},
    {"max_width_deg", ValueType::kDouble},
    {"min_height_deg", ValueType::kDouble},
    {"max_height_deg", ValueType::kDouble},
    {"tab_pad_deg", ValueType::kDouble},
}};
const std::array<KeySpec, 12> kTypeKeys{{
    {"width_min_deg", ValueType::kDouble},
    {"width_max_deg", ValueType::kDouble},
    {"height_min_deg", ValueType::kDouble},
    {"height_max_deg", ValueType::kDouble},
    {"fill_min", ValueType::kDouble},
    {"fill_max", ValueType::kDouble},
    {"aspect_min", ValueType::kDouble},
    {"aspect_max", ValueType::kDouble},
    {"area_min_deg2", ValueType::kDouble},
    {"area_max_deg2", ValueType::kDouble},
    {"hooks_min", ValueType::kInt},
    {"hooks_max", ValueType::kInt},
}};
constexpr std::array<std::string_view, 7> kKindKeys{"whole", "half", "quarter", "8th",
                                                    "16th",  "32nd", "64th"};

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

bool is_known_kind(std::string_view key) {
    for (const std::string_view kind : kKindKeys) {
        if (kind == key) {
            return true;
        }
    }
    return false;
}

common::Result<void> check_value(const KeySpec& spec, const common::Json& value,
                                 const std::string& path) {
    const bool matches =
        spec.type == ValueType::kInt ? value.is_number_integer() : value.is_number();
    if (matches) {
        return {};
    }
    return common::make_error(common::ErrorCode::kConfigError,
                              "config " + path + ": expected " +
                                  std::string(spec.type == ValueType::kInt ? "integer" : "number") +
                                  ", got " + std::string(actual_name(value)));
}

common::Result<void> validate_type_entry(const common::Json& table, const std::string& prefix) {
    for (const auto& [key, value] : table.items()) {
        const std::string path = prefix + "." + key;
        const KeySpec* spec = find_key(kTypeKeys, key);
        if (spec == nullptr) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "unknown config key: " + path);
        }
        if (auto valid = check_value(*spec, value, path); !valid) {
            return valid;
        }
    }
    return {};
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
        if (key == "types") {
            if (!value.is_object()) {
                return common::make_error(common::ErrorCode::kConfigError,
                                          "config measure.rests.types: expected table, got " +
                                              std::string(actual_name(value)));
            }
            for (const auto& [kind, spec] : value.items()) {
                const std::string prefix = "measure.rests.types." + kind;
                if (!is_known_kind(kind)) {
                    return common::make_error(common::ErrorCode::kConfigError,
                                              "unknown config key: " + prefix);
                }
                if (!spec.is_object()) {
                    return common::make_error(common::ErrorCode::kConfigError,
                                              "config " + prefix + ": expected table, got " +
                                                  std::string(actual_name(spec)));
                }
                if (auto valid = validate_type_entry(spec, prefix); !valid) {
                    return valid;
                }
            }
            continue;
        }
        const std::string path = "measure.rests." + key;
        const KeySpec* spec = find_key(kGlobalKeys, key);
        if (spec == nullptr) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "unknown config key: " + path);
        }
        if (auto valid = check_value(*spec, value, path); !valid) {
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

void read_type(const common::Json& table, RestTypeSpec& spec) {
    spec.width_min_deg = common::json_value<double>(table, "width_min_deg", spec.width_min_deg);
    spec.width_max_deg = common::json_value<double>(table, "width_max_deg", spec.width_max_deg);
    spec.height_min_deg = common::json_value<double>(table, "height_min_deg", spec.height_min_deg);
    spec.height_max_deg = common::json_value<double>(table, "height_max_deg", spec.height_max_deg);
    spec.fill_min = common::json_value<double>(table, "fill_min", spec.fill_min);
    spec.fill_max = common::json_value<double>(table, "fill_max", spec.fill_max);
    spec.aspect_min = common::json_value<double>(table, "aspect_min", spec.aspect_min);
    spec.aspect_max = common::json_value<double>(table, "aspect_max", spec.aspect_max);
    spec.area_min_deg2 = common::json_value<double>(table, "area_min_deg2", spec.area_min_deg2);
    spec.area_max_deg2 = common::json_value<double>(table, "area_max_deg2", spec.area_max_deg2);
    spec.hooks_min = common::json_value<int>(table, "hooks_min", spec.hooks_min);
    spec.hooks_max = common::json_value<int>(table, "hooks_max", spec.hooks_max);
}

}  // namespace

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
    global.merge_overlap = common::json_value<double>(*table, "merge_overlap", global.merge_overlap);
    global.merge_gap_deg = common::json_value<double>(*table, "merge_gap_deg", global.merge_gap_deg);
    global.min_area_deg2 = common::json_value<double>(*table, "min_area_deg2", global.min_area_deg2);
    global.min_width_deg = common::json_value<double>(*table, "min_width_deg", global.min_width_deg);
    global.max_width_deg = common::json_value<double>(*table, "max_width_deg", global.max_width_deg);
    global.min_height_deg = common::json_value<double>(*table, "min_height_deg", global.min_height_deg);
    global.max_height_deg = common::json_value<double>(*table, "max_height_deg", global.max_height_deg);
    global.tab_pad_deg = common::json_value<double>(*table, "tab_pad_deg", global.tab_pad_deg);

    if (table->contains("types") && table->at("types").is_object()) {
        const common::Json& types = table->at("types");
        for (std::size_t index = 0; index < kKindKeys.size(); ++index) {
            const std::string key(kKindKeys[index]);
            if (!types.contains(key) || !types.at(key).is_object()) {
                continue;
            }
            read_type(types.at(key), options.thresholds.types[index]);
        }
    }
    return options;
}

}  // namespace aiaomr::measure
