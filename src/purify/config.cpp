#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify {
namespace {

const common::Json* section(const common::Json& config) {
    if (!config.is_object() || !config.contains("purify")) {
        return nullptr;
    }
    const common::Json& table = config["purify"];
    return table.is_object() ? &table : nullptr;
}

template <typename T>
T value_of(const common::Json& table, const char* key, T fallback) {
    if (!table.contains(key)) {
        return fallback;
    }
    try {
        return table.at(key).get<T>();
    } catch (const common::Json::exception&) {
        return fallback;
    }
}

}  // namespace

Result<PurifyOptions> load_options(const common::Json& config) {
    PurifyOptions options;
    const common::Json* table = section(config);
    if (table == nullptr) {
        return options;
    }
    options.enable_deskew = value_of<bool>(*table, "enable_deskew", options.enable_deskew);
    options.enable_denoise = value_of<bool>(*table, "enable_denoise", options.enable_denoise);
    options.min_deskew_deg = value_of<double>(*table, "min_deskew_deg", options.min_deskew_deg);
    options.max_deskew_deg = value_of<double>(*table, "max_deskew_deg", options.max_deskew_deg);
    options.min_overlap = value_of<double>(*table, "min_overlap", options.min_overlap);
    options.max_ui_cover = value_of<double>(*table, "max_ui_cover", options.max_ui_cover);
    options.content_margin = value_of<double>(*table, "content_margin", options.content_margin);
    options.max_side_px = value_of<int>(*table, "max_side_px", options.max_side_px);
    options.max_pages = value_of<int>(*table, "max_pages", options.max_pages);
    options.suppress_color_ui =
        value_of<bool>(*table, "suppress_color_ui", options.suppress_color_ui);
    return options;
}

}  // namespace aiaomr::purify
