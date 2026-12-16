#include "aiaomr/purify/api.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

// [purify] 段 → PurifyOptions。本文件是这些键的唯一清单与校验器：缺键回退默认值；未知键/
// 坏类型/非 table 段/非法 stitch_domain 返回 E_CONFIG_ERROR。子段优先，旧扁平 [purify] 同名
// 键作兼容 fallback（校验同样接受）。
namespace aiaomr::purify {
namespace {

// 类画像（A3）：P 扫描谱线淡（去噪会抹 1–2px 线、亚度噪声不旋转、长页需 8192）；V/S 用 5120。
constexpr double kPMinDeskewDeg = 2.0;
constexpr int kPBudgetPx = 8192;
constexpr int kVSBudgetPx = 5120;

enum class ValueType { kBool, kDouble, kString, kStitchDomain };

struct KeySpec {
    std::string_view key;
    ValueType type;
};

const std::array<KeySpec, 3> kDeskewKeys{{
    {"enable_deskew", ValueType::kBool},
    {"min_deskew_deg", ValueType::kDouble},
    {"max_deskew_deg", ValueType::kDouble},
}};
const std::array<KeySpec, 4> kCleanKeys{{
    {"enable_denoise", ValueType::kBool},
    {"min_overlap", ValueType::kDouble},
    {"max_ui_cover", ValueType::kDouble},
    {"content_margin", ValueType::kDouble},
}};
const std::array<KeySpec, 2> kScaleKeys{{
    {"min_staff_spacing_px", ValueType::kDouble},
    {"max_staff_spacing_px", ValueType::kDouble},
}};
const std::array<KeySpec, 4> kStitchKeys{{
    {"stitch_domain", ValueType::kStitchDomain},
    {"system_margin_deg", ValueType::kDouble},
    {"mark_margin_deg", ValueType::kDouble},
    {"restack_gap_deg", ValueType::kDouble},
}};

bool is_stitch_domain(const common::Json& value) {
    if (!value.is_string()) {
        return false;
    }
    const std::string& domain = value.get_ref<const std::string&>();
    return domain == "scan" || domain == "ordered_sequence" || domain == "video_row";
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

std::string_view expected_name(ValueType type) {
    switch (type) {
    case ValueType::kBool:
        return "boolean";
    case ValueType::kDouble:
        return "number";
    case ValueType::kString:
        return "string";
    case ValueType::kStitchDomain:
        return "scan|ordered_sequence|video_row";
    }
    return "value";
}

bool type_matches(const common::Json& value, ValueType type) {
    switch (type) {
    case ValueType::kBool:
        return value.is_boolean();
    case ValueType::kDouble:
        return value.is_number();
    case ValueType::kString:
        return value.is_string();
    case ValueType::kStitchDomain:
        return is_stitch_domain(value);
    }
    return false;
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

const KeySpec* find_flat_key(std::string_view key) {
    if (const KeySpec* spec = find_key(kDeskewKeys, key); spec != nullptr) {
        return spec;
    }
    if (const KeySpec* spec = find_key(kCleanKeys, key); spec != nullptr) {
        return spec;
    }
    if (const KeySpec* spec = find_key(kScaleKeys, key); spec != nullptr) {
        return spec;
    }
    return find_key(kStitchKeys, key);
}

common::Result<void> check_value(const KeySpec& spec, const common::Json& value,
                                 const std::string& path) {
    if (type_matches(value, spec.type)) {
        return {};
    }
    std::string got = std::string(actual_name(value));
    if (spec.type == ValueType::kStitchDomain && value.is_string()) {
        got = "\"" + value.get<std::string>() + "\"";
    }
    return common::make_error(common::ErrorCode::kConfigError,
                              "config " + path + ": expected " +
                                  std::string(expected_name(spec.type)) + ", got " + got);
}

template <std::size_t N>
common::Result<void> validate_section(const common::Json& table, const std::string& prefix,
                                      const std::array<KeySpec, N>& keys) {
    for (const auto& [key, value] : table.items()) {
        const std::string path = prefix + "." + key;
        const KeySpec* spec = find_key(keys, key);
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

common::Result<void> validate_purify_config(const common::Json& config) {
    if (!config.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError, "config root must be a table");
    }
    if (!config.contains("purify")) {
        return {};
    }
    const common::Json& table = config["purify"];
    if (!table.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError,
                                  "config purify: expected table, got " +
                                      std::string(actual_name(table)));
    }
    for (const auto& [key, value] : table.items()) {
        const std::string path = "purify." + key;
        if (key == "deskew" || key == "clean" || key == "scale" || key == "stitch") {
            if (!value.is_object()) {
                return common::make_error(common::ErrorCode::kConfigError,
                                          "config " + path + ": expected table, got " +
                                              std::string(actual_name(value)));
            }
            common::Result<void> valid;
            if (key == "deskew") {
                valid = validate_section(value, path, kDeskewKeys);
            } else if (key == "clean") {
                valid = validate_section(value, path, kCleanKeys);
            } else if (key == "scale") {
                valid = validate_section(value, path, kScaleKeys);
            } else {
                valid = validate_section(value, path, kStitchKeys);
            }
            if (!valid) {
                return valid;
            }
            continue;
        }
        const KeySpec* spec = find_flat_key(key);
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

const common::Json* section(const common::Json& config) {
    if (!config.is_object() || !config.contains("purify")) {
        return nullptr;
    }
    const common::Json& table = config["purify"];
    return table.is_object() ? &table : nullptr;
}

const common::Json* subsection(const common::Json& table, const char* name) {
    if (!table.contains(name) || !table[name].is_object()) {
        return nullptr;
    }
    return &table[name];
}

template <typename T>
T value(const common::Json& table, const char* sub, const char* key, T fallback) {
    if (const common::Json* child = subsection(table, sub); child != nullptr) {
        return common::json_value<T>(*child, key, fallback);
    }
    return common::json_value<T>(table, key, fallback);
}

}  // namespace

Result<PurifyOptions> load_options(const common::Json& config) {
    if (auto valid = validate_purify_config(config); !valid) {
        return valid.error();
    }
    PurifyOptions options;
    const common::Json* table = section(config);
    if (table == nullptr) {
        return options;
    }

    options.enable_deskew = value<bool>(*table, "deskew", "enable_deskew", options.enable_deskew);
    options.min_deskew_deg = value<double>(*table, "deskew", "min_deskew_deg", options.min_deskew_deg);
    options.max_deskew_deg = value<double>(*table, "deskew", "max_deskew_deg", options.max_deskew_deg);

    options.enable_denoise = value<bool>(*table, "clean", "enable_denoise", options.enable_denoise);
    options.min_overlap = value<double>(*table, "clean", "min_overlap", options.min_overlap);
    options.max_ui_cover = value<double>(*table, "clean", "max_ui_cover", options.max_ui_cover);
    options.content_margin = value<double>(*table, "clean", "content_margin", options.content_margin);

    options.min_staff_spacing_px =
        value<double>(*table, "scale", "min_staff_spacing_px", options.min_staff_spacing_px);
    options.max_staff_spacing_px =
        value<double>(*table, "scale", "max_staff_spacing_px", options.max_staff_spacing_px);

    // 校验已保证只可能是 scan/ordered_sequence/video_row；未知字符串在 validate 期报错。
    const std::string domain =
        value<std::string>(*table, "stitch", "stitch_domain", "ordered_sequence");
    if (domain == "scan") {
        options.stitch_domain = StitchDomain::kScan;
    } else if (domain == "video_row") {
        options.stitch_domain = StitchDomain::kVideoRow;
    } else {
        options.stitch_domain = StitchDomain::kOrderedSequence;
    }
    options.system_margin_deg =
        value<double>(*table, "stitch", "system_margin_deg", options.system_margin_deg);
    options.mark_margin_deg =
        value<double>(*table, "stitch", "mark_margin_deg", options.mark_margin_deg);
    options.restack_gap_deg =
        value<double>(*table, "stitch", "restack_gap_deg", options.restack_gap_deg);
    return options;
}

PurifyOptions resolve_for_class(PurifyOptions options, recognition::InputClass cls,
                                const common::Json& explicit_config) {
    if (cls == recognition::InputClass::kP) {
        // P 扫描谱线淡：中值去噪会抹掉 1–2px 线；旧估角把 -0.5° 噪声当倾斜。显式 --config 优先。
        const common::Json* explicit_table = section(explicit_config);
        const common::Json empty_table = common::Json::object();
        const common::Json& table = explicit_table != nullptr ? *explicit_table : empty_table;
        options.enable_denoise = value<bool>(table, "clean", "enable_denoise", false);
        options.min_deskew_deg = value<double>(table, "deskew", "min_deskew_deg",
                                               std::max(options.min_deskew_deg, kPMinDeskewDeg));
    } else if (cls == recognition::InputClass::kV) {
        // V 视频截图有 UI 叠层和部分重叠：整帧 NCC 容易把重叠段拼重。
        options.stitch_gaps = true;
        options.clean_video_ui = true;
        options.system_stitch = true;
    }
    const int budget = cls == recognition::InputClass::kP ? kPBudgetPx : kVSBudgetPx;
    if (options.input_max_side_px <= 0)
        options.input_max_side_px = budget;
    if (options.page_max_side_px <= 0)
        options.page_max_side_px = budget;
    return options;
}

}  // namespace aiaomr::purify
