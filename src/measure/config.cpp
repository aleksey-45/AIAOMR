#include "aiaomr/measure/api.hpp"

// [measure] 段 -> ReadOptions/MeasureThresholds 的映射；与 configs/measure.toml 的键
// 一一对应。缺键/坏类型回退默认值（默认值 = 计划口径），未知键忽略（与 skeleton/purify 一致）。

namespace aiaomr::measure {
namespace {

const common::Json* section(const common::Json& config) {
    if (!config.is_object() || !config.contains("measure")) {
        return nullptr;
    }
    const common::Json& table = config["measure"];
    return table.is_object() ? &table : nullptr;
}

}  // namespace

Result<ReadOptions> load_options(const common::Json& config) {
    ReadOptions options;
    MeasureThresholds& t = options.thresholds;
    const common::Json* table = section(config);
    if (table == nullptr) {
        return options;
    }

    options.enable_ai_review = common::json_value<bool>(*table, "enable_ai_review", options.enable_ai_review);

    // tab_digits.cpp（M3b）
    t.tab_digits.band_pad_deg =
        common::json_value<double>(*table, "tab_band_pad_deg", t.tab_digits.band_pad_deg);
    t.tab_digits.block_width_min_deg = common::json_value<double>(
        *table, "tab_block_width_min_deg", t.tab_digits.block_width_min_deg);
    t.tab_digits.block_width_max_deg = common::json_value<double>(
        *table, "tab_block_width_max_deg", t.tab_digits.block_width_max_deg);
    t.tab_digits.block_height_min_deg = common::json_value<double>(
        *table, "tab_block_height_min_deg", t.tab_digits.block_height_min_deg);
    t.tab_digits.block_height_max_deg = common::json_value<double>(
        *table, "tab_block_height_max_deg", t.tab_digits.block_height_max_deg);
    t.tab_digits.block_min_area_deg2 = common::json_value<double>(
        *table, "tab_block_min_area_deg2", t.tab_digits.block_min_area_deg2);
    t.tab_digits.glyph_gap_deg =
        common::json_value<double>(*table, "tab_glyph_gap_deg", t.tab_digits.glyph_gap_deg);
    t.tab_digits.max_glyphs =
        common::json_value<int>(*table, "tab_max_glyphs", t.tab_digits.max_glyphs);
    t.tab_digits.string_center_max_deg = common::json_value<double>(
        *table, "tab_string_center_max_deg", t.tab_digits.string_center_max_deg);
    t.tab_digits.slide_height_ratio = common::json_value<double>(
        *table, "tab_slide_height_ratio", t.tab_digits.slide_height_ratio);
    t.tab_digits.slide_width_ratio = common::json_value<double>(
        *table, "tab_slide_width_ratio", t.tab_digits.slide_width_ratio);

    // tab_slides.cpp（M3c）：滑音斜线；长度/间隙单位 = TAB 弦距，角度单位 = 度。
    t.tab_slides.min_angle_deg =
        common::json_value<double>(*table, "tab_slide_min_angle_deg", t.tab_slides.min_angle_deg);
    t.tab_slides.max_angle_deg =
        common::json_value<double>(*table, "tab_slide_max_angle_deg", t.tab_slides.max_angle_deg);
    t.tab_slides.min_length_deg =
        common::json_value<double>(*table, "tab_slide_min_length_deg", t.tab_slides.min_length_deg);
    t.tab_slides.max_link_gap_deg =
        common::json_value<double>(*table, "tab_slide_max_link_gap_deg", t.tab_slides.max_link_gap_deg);
    t.tab_slides.max_center_dy_deg =
        common::json_value<double>(*table, "tab_slide_max_center_dy_deg", t.tab_slides.max_center_dy_deg);
    t.tab_slides.self_overlap =
        common::json_value<double>(*table, "tab_slide_self_overlap", t.tab_slides.self_overlap);
    t.tab_slides.hough_gap_deg =
        common::json_value<double>(*table, "tab_slide_hough_gap_deg", t.tab_slides.hough_gap_deg);

    // tab_glyphs.cpp（M3b）
    t.glyphs.template_width =
        common::json_value<int>(*table, "glyph_template_width", t.glyphs.template_width);
    t.glyphs.template_height =
        common::json_value<int>(*table, "glyph_template_height", t.glyphs.template_height);
    t.glyphs.accept_min = common::json_value<double>(*table, "glyph_accept_min", t.glyphs.accept_min);
    t.glyphs.margin_min = common::json_value<double>(*table, "glyph_margin_min", t.glyphs.margin_min);

    // columns（api.cpp 分组）：chord_gap_deg 单位 = TAB 弦距。
    t.columns.chord_gap_deg =
        common::json_value<double>(*table, "column_chord_gap_deg", t.columns.chord_gap_deg);

    // video_scale（V 视频截图）：覆盖 P 口径的字号带/括号带；单位 = TAB 弦距。
    t.video_scale.block_width_min_deg = common::json_value<double>(
        *table, "video_block_width_min_deg", t.video_scale.block_width_min_deg);
    t.video_scale.block_height_min_deg = common::json_value<double>(
        *table, "video_block_height_min_deg", t.video_scale.block_height_min_deg);
    t.video_scale.paren_min_height_deg = common::json_value<double>(
        *table, "video_paren_min_height_deg", t.video_scale.paren_min_height_deg);
    t.video_scale.paren_max_width_deg = common::json_value<double>(
        *table, "video_paren_max_width_deg", t.video_scale.paren_max_width_deg);
    t.video_scale.paren_max_height_deg = common::json_value<double>(
        *table, "video_paren_max_height_deg", t.video_scale.paren_max_height_deg);
    return options;
}

}  // namespace aiaomr::measure
