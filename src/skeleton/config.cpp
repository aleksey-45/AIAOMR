#include "aiaomr/skeleton/api.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

// [skeleton] 段 → SkeletonOptions/SkeletonThresholds 的映射；与 configs/skeleton.toml 的键
// 一一对应。配置按键的消费方嵌套成 [skeleton.<module>] 子段（common/lines/split/crop）；
// 查找时嵌套段优先，旧扁平 [skeleton] 同名键作 fallback（兼容旧配置）。
// 本文件是这些键的唯一清单与校验器：缺键回退默认值；未知键/坏类型/非 table 段返回
// E_CONFIG_ERROR。keep_crop_sub_images 是运行期选项（CLI 按 dump/review 设置），不对应 TOML 键。

namespace aiaomr::skeleton {
namespace {

enum class ValueType { kBool, kInt, kDouble };

struct KeySpec {
    std::string_view key;
    ValueType type;
};

const std::array<KeySpec, 7> kCommonKeys{{
    {"repeat_dot_max_deg", ValueType::kDouble},
    {"repeat_dot_min_area_deg2", ValueType::kDouble},
    {"repeat_dot_reach_deg", ValueType::kDouble},
    {"repeat_dot_row_tol_deg", ValueType::kDouble},
    {"merge_gap_deg", ValueType::kDouble},
    {"merge_dy_deg", ValueType::kDouble},
    {"merge_dh_ratio", ValueType::kDouble},
}};
const std::array<KeySpec, 4> kLinesKeys{{
    {"line_spacing_tol", ValueType::kDouble},
    {"tab_spacing_ratio", ValueType::kDouble},
    {"tab_gap_min_deg", ValueType::kDouble},
    {"tab_gap_max_deg", ValueType::kDouble},
}};
const std::array<KeySpec, 9> kSplitKeys{{
    {"staff_bar_coverage", ValueType::kDouble},
    {"tab_bar_coverage", ValueType::kDouble},
    {"bar_cluster_gap_deg", ValueType::kDouble},
    {"min_measure_width_deg", ValueType::kDouble},
    {"interior_margin_deg", ValueType::kDouble},
    {"tab_band_trusted_deg", ValueType::kDouble},
    {"edge_gap_deg", ValueType::kDouble},
    {"edge_take_deg", ValueType::kDouble},
    {"edge_clear_deg", ValueType::kDouble},
}};
const std::array<KeySpec, 2> kCropKeys{{
    {"crop_margin_deg", ValueType::kDouble},
    {"boundary_trim_search_deg", ValueType::kDouble},
}};
// 全局配置项只在 [skeleton] 顶层（不属于任何子段）。
const std::array<KeySpec, 2> kRootKeys{{
    {"max_pages", ValueType::kInt},
    {"max_measures", ValueType::kInt},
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

std::string_view expected_name(ValueType type) {
    switch (type) {
    case ValueType::kBool:
        return "boolean";
    case ValueType::kInt:
        return "integer";
    case ValueType::kDouble:
        return "number";
    }
    return "value";
}

bool type_matches(const common::Json& value, ValueType type) {
    switch (type) {
    case ValueType::kBool:
        return value.is_boolean();
    case ValueType::kInt:
        return value.is_number_integer();
    case ValueType::kDouble:
        return value.is_number();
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

const KeySpec* find_flat_threshold(std::string_view key) {
    if (const KeySpec* spec = find_key(kCommonKeys, key); spec != nullptr) {
        return spec;
    }
    if (const KeySpec* spec = find_key(kLinesKeys, key); spec != nullptr) {
        return spec;
    }
    if (const KeySpec* spec = find_key(kSplitKeys, key); spec != nullptr) {
        return spec;
    }
    return find_key(kCropKeys, key);
}

common::Result<void> check_value(const KeySpec& spec, const common::Json& value,
                                 const std::string& path) {
    if (type_matches(value, spec.type)) {
        return {};
    }
    return common::make_error(common::ErrorCode::kConfigError,
                              "config " + path + ": expected " +
                                  std::string(expected_name(spec.type)) + ", got " +
                                  std::string(actual_name(value)));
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

common::Result<void> validate_skeleton_config(const common::Json& config) {
    if (!config.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError, "config root must be a table");
    }
    if (!config.contains("skeleton")) {
        return {};
    }
    const common::Json& table = config["skeleton"];
    if (!table.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError,
                                  "config skeleton: expected table, got " +
                                      std::string(actual_name(table)));
    }
    for (const auto& [key, value] : table.items()) {
        const std::string path = "skeleton." + key;
        if (key == "common" || key == "lines" || key == "split" || key == "crop") {
            if (!value.is_object()) {
                return common::make_error(common::ErrorCode::kConfigError,
                                          "config " + path + ": expected table, got " +
                                              std::string(actual_name(value)));
            }
            common::Result<void> valid;
            if (key == "common") {
                valid = validate_section(value, path, kCommonKeys);
            } else if (key == "lines") {
                valid = validate_section(value, path, kLinesKeys);
            } else if (key == "split") {
                valid = validate_section(value, path, kSplitKeys);
            } else {
                valid = validate_section(value, path, kCropKeys);
            }
            if (!valid) {
                return valid;
            }
            continue;
        }
        if (const KeySpec* root = find_key(kRootKeys, key); root != nullptr) {
            if (auto valid = check_value(*root, value, path); !valid) {
                return valid;
            }
            continue;
        }
        const KeySpec* spec = find_flat_threshold(key);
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

// [skeleton] 段本身。
const common::Json* section(const common::Json& config) {
    if (!config.is_object() || !config.contains("skeleton")) {
        return nullptr;
    }
    const common::Json& table = config["skeleton"];
    return table.is_object() ? &table : nullptr;
}

const common::Json& empty_table() {
    static const common::Json empty = common::Json::object();
    return empty;
}

// [skeleton] 下名为 name 的嵌套子段；不存在/非 object 时返回空表（该段全部走旧扁平 fallback）。
const common::Json& subsection(const common::Json& flat, const char* name) {
    if (!flat.contains(name)) {
        return empty_table();
    }
    const common::Json& table = flat.at(name);
    return table.is_object() ? table : empty_table();
}

// 键查找：优先嵌套子段，缺键时回退旧扁平 [skeleton] 同名键。校验期已保证坏类型报错。
class Reader {
  public:
    Reader(const common::Json& nested, const common::Json& flat) : nested_{nested}, flat_{flat} {}

    template <typename T>
    T get(const char* key, T fallback) const {
        if (nested_.is_object() && nested_.contains(key)) {
            return common::json_value<T>(nested_, key, fallback);
        }
        return common::json_value<T>(flat_, key, fallback);
    }

  private:
    const common::Json& nested_;
    const common::Json& flat_;
};

void load_layout_options(SkeletonOptions& options, const common::Json& flat) {
    SkeletonThresholds& t = options.thresholds;
    // 全局配置项只在 [skeleton] 顶层（nested 与 flat 是同一张表）。
    const Reader root{flat, flat};
    options.max_pages = root.get<int>("max_pages", options.max_pages);
    options.max_measures = root.get<int>("max_measures", options.max_measures);

    // 反复圆点（split/marks 共用）
    const Reader common{subsection(flat, "common"), flat};
    t.common.repeat_dot_max_deg =
        common.get<double>("repeat_dot_max_deg", t.common.repeat_dot_max_deg);
    t.common.repeat_dot_min_area_deg2 =
        common.get<double>("repeat_dot_min_area_deg2", t.common.repeat_dot_min_area_deg2);
    t.common.repeat_dot_reach_deg =
        common.get<double>("repeat_dot_reach_deg", t.common.repeat_dot_reach_deg);
    t.common.repeat_dot_row_tol_deg =
        common.get<double>("repeat_dot_row_tol_deg", t.common.repeat_dot_row_tol_deg);
    t.common.merge_gap_deg = common.get<double>("merge_gap_deg", t.common.merge_gap_deg);
    t.common.merge_dy_deg = common.get<double>("merge_dy_deg", t.common.merge_dy_deg);
    t.common.merge_dh_ratio = common.get<double>("merge_dh_ratio", t.common.merge_dh_ratio);

    // lines.cpp
    const Reader lines{subsection(flat, "lines"), flat};
    t.lines.line_spacing_tol = lines.get<double>("line_spacing_tol", t.lines.line_spacing_tol);
    t.lines.tab_spacing_ratio = lines.get<double>("tab_spacing_ratio", t.lines.tab_spacing_ratio);
    t.lines.tab_gap_min_deg = lines.get<double>("tab_gap_min_deg", t.lines.tab_gap_min_deg);
    t.lines.tab_gap_max_deg = lines.get<double>("tab_gap_max_deg", t.lines.tab_gap_max_deg);

    // measure_split.cpp
    const Reader split{subsection(flat, "split"), flat};
    t.split.staff_bar_coverage =
        split.get<double>("staff_bar_coverage", t.split.staff_bar_coverage);
    t.split.tab_bar_coverage = split.get<double>("tab_bar_coverage", t.split.tab_bar_coverage);
    t.split.bar_cluster_gap_deg =
        split.get<double>("bar_cluster_gap_deg", t.split.bar_cluster_gap_deg);
    t.split.min_measure_width_deg =
        split.get<double>("min_measure_width_deg", t.split.min_measure_width_deg);
    t.split.interior_margin_deg =
        split.get<double>("interior_margin_deg", t.split.interior_margin_deg);
    t.split.tab_band_trusted_deg =
        split.get<double>("tab_band_trusted_deg", t.split.tab_band_trusted_deg);
    t.split.edge_gap_deg = split.get<double>("edge_gap_deg", t.split.edge_gap_deg);
    t.split.edge_take_deg = split.get<double>("edge_take_deg", t.split.edge_take_deg);
    t.split.edge_clear_deg = split.get<double>("edge_clear_deg", t.split.edge_clear_deg);

    // api.cpp：裁片
    const Reader crop{subsection(flat, "crop"), flat};
    t.crop.crop_margin_deg = crop.get<double>("crop_margin_deg", t.crop.crop_margin_deg);
    t.crop.boundary_trim_search_deg =
        crop.get<double>("boundary_trim_search_deg", t.crop.boundary_trim_search_deg);
}

}  // namespace

Result<SkeletonOptions> load_options(const common::Json& config) {
    if (auto valid = validate_skeleton_config(config); !valid) {
        return valid.error();
    }
    SkeletonOptions options;
    const common::Json* flat = section(config);
    if (flat == nullptr) {
        return options;
    }
    load_layout_options(options, *flat);
    return options;
}

}  // namespace aiaomr::skeleton
