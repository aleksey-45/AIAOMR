#include "config.hpp"

#include <initializer_list>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace aiaomr::cli {
namespace fs = std::filesystem;
namespace {

// 未知键校验 schema：登记所有合法的叶子键路径与子段路径。配置消费方在各层 load_options，
// 这里只登记“哪些键存在”，避免拼错键后静默回退默认值（outline §5：未知键报错）。
struct ConfigSchema {
    std::set<std::string, std::less<>> keys;
    std::set<std::string, std::less<>> sections;
};

void add_keys(ConfigSchema& schema, const std::string& prefix,
              std::initializer_list<std::string_view> names) {
    for (const std::string_view name : names) {
        std::string path = prefix;
        if (!path.empty()) {
            path.push_back('.');
        }
        path.append(name);
        schema.keys.emplace(std::move(path));
    }
}

void add_sections(ConfigSchema& schema, std::initializer_list<std::string_view> names) {
    for (const std::string_view name : names) {
        schema.sections.emplace(name);
    }
}

const ConfigSchema& schema() {
    static const ConfigSchema schema = [] {
        ConfigSchema s;
        add_sections(s, {"recognition", "purify", "skeleton", "measure"});

        add_keys(s, "recognition",
                 {"max_side_px", "max_pixels", "min_side_px", "jpeg_quality", "timeout_ms",
                  "max_retries", "string_count", "stub_path"});

        // purify 同时接受子段与旧扁平键（purify/config.cpp 的兼容 fallback）。
        add_keys(s, "purify",
                 {"enable_deskew", "min_deskew_deg", "max_deskew_deg", "enable_denoise",
                  "min_overlap", "max_ui_cover", "content_margin", "min_staff_spacing_px",
                  "max_staff_spacing_px", "stitch_domain", "system_margin_deg", "mark_margin_deg",
                  "restack_gap_deg"});
        add_sections(s, {"purify.deskew", "purify.clean", "purify.scale", "purify.stitch"});
        add_keys(s, "purify.deskew", {"enable_deskew", "min_deskew_deg", "max_deskew_deg"});
        add_keys(s, "purify.clean",
                 {"enable_denoise", "min_overlap", "max_ui_cover", "content_margin"});
        add_keys(s, "purify.scale", {"min_staff_spacing_px", "max_staff_spacing_px"});
        add_keys(s, "purify.stitch",
                 {"stitch_domain", "system_margin_deg", "mark_margin_deg", "restack_gap_deg"});

        // skeleton 同时接受子段与旧扁平键（skeleton/config.cpp 的兼容 fallback）。
        add_keys(s, "skeleton",
                 {"max_pages",
                  "max_measures",
                  "repeat_dot_max_deg",
                  "repeat_dot_min_area_deg2",
                  "repeat_dot_reach_deg",
                  "repeat_dot_row_tol_deg",
                  "merge_gap_deg",
                  "merge_dy_deg",
                  "merge_dh_ratio",
                  "line_spacing_tol",
                  "tab_spacing_ratio",
                  "tab_gap_min_deg",
                  "tab_gap_max_deg",
                  "staff_bar_coverage",
                  "tab_bar_coverage",
                  "bar_cluster_gap_deg",
                  "min_measure_width_deg",
                  "interior_margin_deg",
                  "tab_band_trusted_deg",
                  "edge_gap_deg",
                  "edge_take_deg",
                  "edge_clear_deg",
                  "crop_margin_deg",
                  "boundary_trim_search_deg"});
        add_sections(s, {"skeleton.common", "skeleton.lines", "skeleton.split", "skeleton.crop"});
        add_keys(s, "skeleton.common",
                 {"repeat_dot_max_deg", "repeat_dot_min_area_deg2", "repeat_dot_reach_deg",
                  "repeat_dot_row_tol_deg", "merge_gap_deg", "merge_dy_deg", "merge_dh_ratio"});
        add_keys(s, "skeleton.lines",
                 {"line_spacing_tol", "tab_spacing_ratio", "tab_gap_min_deg", "tab_gap_max_deg"});
        add_keys(s, "skeleton.split",
                 {"staff_bar_coverage", "tab_bar_coverage", "bar_cluster_gap_deg",
                  "min_measure_width_deg", "interior_margin_deg", "tab_band_trusted_deg",
                  "edge_gap_deg", "edge_take_deg", "edge_clear_deg"});
        add_keys(s, "skeleton.crop", {"crop_margin_deg", "boundary_trim_search_deg"});

        add_keys(s, "measure.rests",
                 {"band_pad_deg", "merge_overlap", "merge_gap_deg", "min_area_deg2",
                  "min_width_deg", "max_width_deg", "min_height_deg", "max_height_deg",
                  "tab_pad_deg"});
        add_sections(s, {"measure.rests", "measure.rests.types"});
        static constexpr std::string_view kRestTypes[] = {"whole", "half", "quarter", "8th",
                                                          "16th",  "32nd", "64th"};
        for (const std::string_view kind : kRestTypes) {
            const std::string path = "measure.rests.types." + std::string(kind);
            s.sections.emplace(path);
            add_keys(s, path,
                     {"width_min_deg", "width_max_deg", "height_min_deg", "height_max_deg",
                      "fill_min", "fill_max", "aspect_min", "aspect_max", "area_min_deg2",
                      "area_max_deg2", "hooks_min", "hooks_max"});
        }
        return s;
    }();
    return schema;
}

common::Result<void> validate_object(const common::Json& table, const std::string& prefix) {
    const ConfigSchema& spec = schema();
    for (const auto& [key, value] : table.items()) {
        std::string path = prefix;
        if (!path.empty()) {
            path.push_back('.');
        }
        path += key;
        if (value.is_object()) {
            if (spec.sections.find(path) == spec.sections.end()) {
                return common::make_error(common::ErrorCode::kConfigError,
                                          "unknown config section: " + path);
            }
            if (auto valid = validate_object(value, path); !valid) {
                return valid;
            }
            continue;
        }
        if (spec.keys.find(path) == spec.keys.end()) {
            return common::make_error(common::ErrorCode::kConfigError,
                                      "unknown config key: " + path);
        }
    }
    return common::Result<void>{};
}

} // namespace

common::Result<void> validate_config(const common::Json& config) {
    if (!config.is_object()) {
        return common::make_error(common::ErrorCode::kConfigError, "config root must be a table");
    }
    return validate_object(config, "");
}

common::Result<common::Json> load_merged_config(const fs::path& extra_config) {
    common::Json config = common::Json::object();
    for (const char* name : {"configs/recognition.toml", "configs/purify.toml",
                             "configs/skeleton.toml", "configs/measure.toml"}) {
        const fs::path path = name;
        if (!fs::is_regular_file(path)) {
            continue;
        }
        auto loaded = common::load_config(path);
        if (!loaded) {
            return common::make_error(loaded.error().code,
                                      "config " + path.string() + ": " + loaded.error().message);
        }
        for (auto& [key, value] : loaded.value().items()) {
            config[key] = value;
        }
    }
    if (!extra_config.empty()) {
        auto loaded = common::load_config(extra_config);
        if (!loaded) {
            return common::make_error(loaded.error().code, "config " + extra_config.string() +
                                                               ": " + loaded.error().message);
        }
        for (auto& [key, value] : loaded.value().items()) {
            config[key] = value;
        }
    }
    if (auto valid = validate_config(config); !valid) {
        return common::make_error(valid.error().code, valid.error().message);
    }
    return config;
}

} // namespace aiaomr::cli
