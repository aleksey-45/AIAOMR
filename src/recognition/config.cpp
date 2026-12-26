#include "aiaomr/recognition/api.hpp"

#include <array>
#include <string>
#include <string_view>

// [recognition] 段 → RecognizeOptions。本文件是这些键的唯一清单与校验器：缺键回退默认值；
// 未知键/坏类型/非 table 段返回 E_CONFIG_ERROR，不静默回退。
namespace aiaomr::recognition {
namespace {

enum class ValueType { kBool, kInt, kString };

struct KeySpec {
    std::string_view key;
    ValueType type;
};

const std::array<KeySpec, 8> kRecognitionKeys{{
    {"max_side_px", ValueType::kInt},
    {"max_pixels", ValueType::kInt},
    {"min_side_px", ValueType::kInt},
    {"jpeg_quality", ValueType::kInt},
    {"timeout_ms", ValueType::kInt},
    {"max_retries", ValueType::kInt},
    {"string_count", ValueType::kInt},
    {"stub_path", ValueType::kString},
}};

std::string_view expected_name(ValueType type) {
    switch (type) {
    case ValueType::kBool:
        return "boolean";
    case ValueType::kInt:
        return "integer";
    case ValueType::kString:
        return "string";
    }
    return "value";
}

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

bool type_matches(const common::Json& value, ValueType type) {
    switch (type) {
    case ValueType::kBool:
        return value.is_boolean();
    case ValueType::kInt:
        return value.is_number_integer();
    case ValueType::kString:
        return value.is_string();
    }
    return false;
}

common::Result<void> validate_recognition_config(const common::Json& config) {
    if (!config.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError, "config root must be a table");
    }
    if (!config.contains("recognition")) {
        return {};
    }
    const common::Json& table = config["recognition"];
    if (!table.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError,
                                  "config recognition: expected table, got " +
                                      std::string(actual_name(table)));
    }
    for (const auto& [key, value] : table.items()) {
        const std::string path = "recognition." + key;
        const KeySpec* spec = nullptr;
        for (const KeySpec& candidate : kRecognitionKeys) {
            if (candidate.key == key) {
                spec = &candidate;
                break;
            }
        }
        if (spec == nullptr) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "unknown config key: " + path);
        }
        if (!type_matches(value, spec->type)) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "config " + path + ": expected " +
                                          std::string(expected_name(spec->type)) + ", got " +
                                          std::string(actual_name(value)));
        }
    }
    return {};
}

const common::Json* section(const common::Json& config) {
    if (!config.is_object() || !config.contains("recognition")) {
        return nullptr;
    }
    const common::Json& table = config["recognition"];
    return table.is_object() ? &table : nullptr;
}

} // namespace

Result<RecognizeOptions> load_options(const common::Json& config) {
    if (auto valid = validate_recognition_config(config); !valid) {
        return valid.error();
    }
    RecognizeOptions options;
    const common::Json* table = section(config);
    if (table == nullptr) {
        return options;
    }
    options.max_side_px = common::json_value<int>(*table, "max_side_px", options.max_side_px);
    options.max_pixels = common::json_value<int>(*table, "max_pixels", options.max_pixels);
    options.min_side_px = common::json_value<int>(*table, "min_side_px", options.min_side_px);
    options.jpeg_quality = common::json_value<int>(*table, "jpeg_quality", options.jpeg_quality);
    options.timeout_ms = common::json_value<int>(*table, "timeout_ms", options.timeout_ms);
    options.max_retries = common::json_value<int>(*table, "max_retries", options.max_retries);
    const int configured_strings = common::json_value<int>(*table, "string_count", 0);
    if (configured_strings > 12) {
        // 与 validate_profile 的 4..12 同口径：越界在配置期就报 E_CONFIG_ERROR，
        // 否则每张图都会在 recognize 里以 E_INPUT_ERROR 失败。
        return common::make_error(
            common::ErrorCode::kConfigError,
            "config recognition.string_count=" + std::to_string(configured_strings) +
                " 越界（4..12 写入 hint；1..3 忽略）");
    }
    if (!options.string_count_hint.has_value() && configured_strings >= 4) {
        options.string_count_hint = configured_strings;
    }
    // stub 回放路径：缺键留空，由 CLI 参数期再判 provider=stub 是否缺路径（P0-12）；
    // 坏类型已在本文件校验期报 E_CONFIG_ERROR。
    const std::string configured_stub = common::json_value<std::string>(*table, "stub_path", "");
    if (!configured_stub.empty()) {
        options.stub_path = configured_stub;
    }
    return options;
}

} // namespace aiaomr::recognition
