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
    // 拆分后的显式键；缺省 0 = 旧行为（由 max_side_px/CLI 类默认决定）。
    options.input_max_side_px =
        value_of<int>(*table, "input_max_side_px", options.input_max_side_px);
    options.page_max_side_px = value_of<int>(*table, "page_max_side_px", options.page_max_side_px);
    if (options.page_max_side_px > 0) {
        // deprecated 旧字段镜像 page：输出侧尚未迁移的调用方（stitch/restack）语义正确。
        options.max_side_px = options.page_max_side_px;
    }
    options.target_tab_band_px =
        value_of<int>(*table, "target_tab_band_px", options.target_tab_band_px);
    options.max_pages = value_of<int>(*table, "max_pages", options.max_pages);
    options.system_stitch = value_of<bool>(*table, "system_stitch", options.system_stitch);
    options.row_mode = value_of<bool>(*table, "row_mode", options.row_mode);
    options.row_mode_force = value_of<bool>(*table, "row_mode_force", options.row_mode_force);
    const std::string domain = value_of<std::string>(*table, "stitch_domain", "ordered_sequence");
    if (domain == "scan") {
        options.stitch_domain = StitchDomain::kScan;
    } else if (domain == "video_row") {
        options.stitch_domain = StitchDomain::kVideoRow;
    } else {
        options.stitch_domain = StitchDomain::kOrderedSequence;
    }
    options.preserve_input_pages =
        value_of<bool>(*table, "preserve_input_pages", options.preserve_input_pages);
    options.music_roi_trim =
        value_of<bool>(*table, "music_roi_trim", options.music_roi_trim);
    options.detect_systems = value_of<bool>(*table, "detect_systems", options.detect_systems);
    options.restack = value_of<bool>(*table, "restack", options.restack);
    options.system_margin_deg =
        value_of<double>(*table, "system_margin_deg", options.system_margin_deg);
    options.mark_margin_deg = value_of<double>(*table, "mark_margin_deg", options.mark_margin_deg);
    options.restack_gap_deg = value_of<double>(*table, "restack_gap_deg", options.restack_gap_deg);
    return options;
}

}  // namespace aiaomr::purify
