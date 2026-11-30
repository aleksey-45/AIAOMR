#include "aiaomr/measure/api.hpp"

#include <array>
#include <string_view>

// [measure.rests] -> RestOptions。缺段/缺键回退默认值；坏类型回退默认（与 config.cpp 同口径）。
// 每个键在 configs/measure.toml 里都有注释；每类 types.<kind> 的字段与 RestTypeSpec 一一对应。

namespace aiaomr::measure {
namespace {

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
    RestOptions options;
    const common::Json* table = rests_table(config);
    if (table == nullptr) {
        return options;
    }

    RestThresholds::Global& global = options.thresholds.global;
    global.band_pad_deg = common::json_value<double>(*table, "band_pad_deg", global.band_pad_deg);
    global.line_row_pad_px = common::json_value<int>(*table, "line_row_pad_px", global.line_row_pad_px);
    global.merge_overlap = common::json_value<double>(*table, "merge_overlap", global.merge_overlap);
    global.merge_gap_deg = common::json_value<double>(*table, "merge_gap_deg", global.merge_gap_deg);
    global.min_area_deg2 = common::json_value<double>(*table, "min_area_deg2", global.min_area_deg2);
    global.min_width_deg = common::json_value<double>(*table, "min_width_deg", global.min_width_deg);
    global.max_width_deg = common::json_value<double>(*table, "max_width_deg", global.max_width_deg);
    global.min_height_deg = common::json_value<double>(*table, "min_height_deg", global.min_height_deg);
    global.max_height_deg = common::json_value<double>(*table, "max_height_deg", global.max_height_deg);
    global.tab_pad_deg = common::json_value<double>(*table, "tab_pad_deg", global.tab_pad_deg);

    static constexpr std::array<std::string_view, 7> kKindKeys{
        "whole", "half", "quarter", "8th", "16th", "32nd", "64th"};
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
