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

}  // namespace

Result<PurifyOptions> load_options(const common::Json& config) {
    PurifyOptions options;
    const common::Json* table = section(config);
    if (table == nullptr) {
        return options;
    }
    options.enable_deskew = common::json_value<bool>(*table, "enable_deskew", options.enable_deskew);
    options.enable_denoise = common::json_value<bool>(*table, "enable_denoise", options.enable_denoise);
    options.min_deskew_deg = common::json_value<double>(*table, "min_deskew_deg", options.min_deskew_deg);
    options.max_deskew_deg = common::json_value<double>(*table, "max_deskew_deg", options.max_deskew_deg);
    options.min_overlap = common::json_value<double>(*table, "min_overlap", options.min_overlap);
    options.max_ui_cover = common::json_value<double>(*table, "max_ui_cover", options.max_ui_cover);
    options.content_margin = common::json_value<double>(*table, "content_margin", options.content_margin);
    options.max_side_px = common::json_value<int>(*table, "max_side_px", options.max_side_px);
    options.min_staff_spacing_px = common::json_value<double>(
        *table, "min_staff_spacing_px", options.min_staff_spacing_px);
    options.max_staff_spacing_px = common::json_value<double>(
        *table, "max_staff_spacing_px", options.max_staff_spacing_px);
    options.max_input_upscale =
        common::json_value<double>(*table, "max_input_upscale", options.max_input_upscale);
    options.max_input_downscale =
        common::json_value<double>(*table, "max_input_downscale", options.max_input_downscale);
    // 拆分后的显式键；缺省 0 = 旧行为（由 max_side_px/CLI 类默认决定）。
    options.input_max_side_px =
        common::json_value<int>(*table, "input_max_side_px", options.input_max_side_px);
    options.page_max_side_px = common::json_value<int>(*table, "page_max_side_px", options.page_max_side_px);
    if (options.page_max_side_px > 0) {
        // deprecated 旧字段镜像 page：输出侧尚未迁移的调用方（stitch/restack）语义正确。
        options.max_side_px = options.page_max_side_px;
    }
    options.max_pages = common::json_value<int>(*table, "max_pages", options.max_pages);
    options.system_stitch = common::json_value<bool>(*table, "system_stitch", options.system_stitch);
    options.row_mode = common::json_value<bool>(*table, "row_mode", options.row_mode);
    options.row_mode_force = common::json_value<bool>(*table, "row_mode_force", options.row_mode_force);
    const std::string domain = common::json_value<std::string>(*table, "stitch_domain", "ordered_sequence");
    if (domain == "scan") {
        options.stitch_domain = StitchDomain::kScan;
    } else if (domain == "video_row") {
        options.stitch_domain = StitchDomain::kVideoRow;
    } else {
        options.stitch_domain = StitchDomain::kOrderedSequence;
    }
    options.preserve_input_pages =
        common::json_value<bool>(*table, "preserve_input_pages", options.preserve_input_pages);
    options.music_roi_trim =
        common::json_value<bool>(*table, "music_roi_trim", options.music_roi_trim);
    options.detect_systems = common::json_value<bool>(*table, "detect_systems", options.detect_systems);
    options.restack = common::json_value<bool>(*table, "restack", options.restack);
    options.system_margin_deg =
        common::json_value<double>(*table, "system_margin_deg", options.system_margin_deg);
    options.mark_margin_deg = common::json_value<double>(*table, "mark_margin_deg", options.mark_margin_deg);
    options.restack_gap_deg = common::json_value<double>(*table, "restack_gap_deg", options.restack_gap_deg);
    return options;
}

}  // namespace aiaomr::purify
