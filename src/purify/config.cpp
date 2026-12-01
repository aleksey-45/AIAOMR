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
    options.target_tab_band_px =
        value<int>(*table, "scale", "target_tab_band_px", options.target_tab_band_px);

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

}  // namespace aiaomr::purify
