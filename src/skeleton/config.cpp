#include "aiaomr/skeleton/api.hpp"

#include <type_traits>

// [skeleton] 段 → SkeletonOptions/SkeletonThresholds 的映射；与 configs/skeleton.toml 的键
// 一一对应。缺键/坏类型回退默认值（默认值 = M2 层内常量），未知键忽略（与 purify 一致）。

namespace aiaomr::skeleton {
namespace {

const common::Json* section(const common::Json& config) {
    if (!config.is_object() || !config.contains("skeleton")) {
        return nullptr;
    }
    const common::Json& table = config["skeleton"];
    return table.is_object() ? &table : nullptr;
}

// 严格类型：bool/int/double 之间不做隐式转换，类型不符即回退默认（配置写错时静默取错值
// 比回退更危险）。兼容 TOML 整数赋给 double（如 crop_margin_deg = 1）。
template <typename T>
T value_of(const common::Json& table, const char* key, T fallback) {
    if (!table.contains(key)) {
        return fallback;
    }
    const common::Json& value = table.at(key);
    if constexpr (std::is_same_v<T, bool>) {
        if (!value.is_boolean()) {
            return fallback;
        }
    } else if constexpr (std::is_integral_v<T>) {
        if (!value.is_number_integer()) {
            return fallback;
        }
    } else {
        if (!value.is_number()) {
            return fallback;
        }
    }
    try {
        return value.get<T>();
    } catch (const common::Json::exception&) {
        return fallback;
    }
}

}  // namespace

Result<SkeletonOptions> load_options(const common::Json& config) {
    SkeletonOptions options;
    SkeletonThresholds& t = options.thresholds;
    const common::Json* table = section(config);
    if (table == nullptr) {
        return options;
    }

    options.max_pages = value_of<int>(*table, "max_pages", options.max_pages);
    options.max_measures = value_of<int>(*table, "max_measures", options.max_measures);
    options.video_scale = value_of<bool>(*table, "video_scale", options.video_scale);

    // 反复圆点（split/marks 共用）
    t.common.repeat_dot_max_deg =
        value_of<double>(*table, "repeat_dot_max_deg", t.common.repeat_dot_max_deg);
    t.common.repeat_dot_min_area =
        value_of<int>(*table, "repeat_dot_min_area", t.common.repeat_dot_min_area);

    // lines.cpp
    t.lines.staff_lines = value_of<int>(*table, "staff_lines", t.lines.staff_lines);
    t.lines.line_spacing_tol =
        value_of<double>(*table, "line_spacing_tol", t.lines.line_spacing_tol);
    t.lines.tab_spacing_ratio =
        value_of<double>(*table, "tab_spacing_ratio", t.lines.tab_spacing_ratio);
    t.lines.tab_gap_min_deg =
        value_of<double>(*table, "tab_gap_min_deg", t.lines.tab_gap_min_deg);
    t.lines.tab_gap_max_deg =
        value_of<double>(*table, "tab_gap_max_deg", t.lines.tab_gap_max_deg);

    // measure_split.cpp
    t.split.staff_bar_coverage =
        value_of<double>(*table, "staff_bar_coverage", t.split.staff_bar_coverage);
    t.split.tab_bar_coverage =
        value_of<double>(*table, "tab_bar_coverage", t.split.tab_bar_coverage);
    t.split.bar_cluster_gap_deg =
        value_of<double>(*table, "bar_cluster_gap_deg", t.split.bar_cluster_gap_deg);
    t.split.bar_cluster_gap_px =
        value_of<int>(*table, "bar_cluster_gap_px", t.split.bar_cluster_gap_px);
    t.split.min_measure_width_px =
        value_of<int>(*table, "min_measure_width_px", t.split.min_measure_width_px);
    t.split.repeat_reach_deg =
        value_of<double>(*table, "repeat_reach_deg", t.split.repeat_reach_deg);
    t.split.repeat_dot_row_tol_deg =
        value_of<double>(*table, "repeat_dot_row_tol_deg", t.split.repeat_dot_row_tol_deg);
    t.split.interior_margin_deg =
        value_of<double>(*table, "interior_margin_deg", t.split.interior_margin_deg);
    t.split.tab_band_trusted_deg =
        value_of<double>(*table, "tab_band_trusted_deg", t.split.tab_band_trusted_deg);
    t.split.edge_gap_deg = value_of<double>(*table, "edge_gap_deg", t.split.edge_gap_deg);
    t.split.edge_take_deg = value_of<double>(*table, "edge_take_deg", t.split.edge_take_deg);
    t.split.edge_clear_deg = value_of<double>(*table, "edge_clear_deg", t.split.edge_clear_deg);

    // api.cpp：裁片
    t.crop.crop_margin_deg =
        value_of<double>(*table, "crop_margin_deg", t.crop.crop_margin_deg);
    t.crop.boundary_trim_search_deg = value_of<double>(
        *table, "boundary_trim_search_deg", t.crop.boundary_trim_search_deg);
    t.crop.max_crop_px = value_of<int>(*table, "max_crop_px", t.crop.max_crop_px);

    // meta.cpp：系统 header
    t.header.region_ratio =
        value_of<double>(*table, "header_region_ratio", t.header.region_ratio);
    t.header.band_pad_deg =
        value_of<double>(*table, "header_band_pad_deg", t.header.band_pad_deg);
    t.header.window_deg = value_of<double>(*table, "header_window_deg", t.header.window_deg);
    t.header.start_gap_deg =
        value_of<double>(*table, "header_start_gap_deg", t.header.start_gap_deg);
    t.header.join_gap_deg =
        value_of<double>(*table, "header_join_gap_deg", t.header.join_gap_deg);
    t.header.end_pad_deg = value_of<double>(*table, "header_end_pad_deg", t.header.end_pad_deg);
    t.header.block_min_area_deg2 =
        value_of<double>(*table, "header_block_min_area_deg2", t.header.block_min_area_deg2);
    t.header.line_row_pad_px =
        value_of<int>(*table, "header_line_row_pad_px", t.header.line_row_pad_px);
    t.header.clef_min_width_deg =
        value_of<double>(*table, "clef_min_width_deg", t.header.clef_min_width_deg);
    t.header.clef_max_width_deg =
        value_of<double>(*table, "clef_max_width_deg", t.header.clef_max_width_deg);
    t.header.clef_min_height_deg =
        value_of<double>(*table, "clef_min_height_deg", t.header.clef_min_height_deg);
    t.header.clef_dot_max_deg =
        value_of<double>(*table, "clef_dot_max_deg", t.header.clef_dot_max_deg);
    t.header.clef_dot_min_height_deg =
        value_of<double>(*table, "clef_dot_min_height_deg", t.header.clef_dot_min_height_deg);
    t.header.clef_dot_min_area =
        value_of<int>(*table, "clef_dot_min_area", t.header.clef_dot_min_area);
    t.header.clef_dot_reach_deg =
        value_of<double>(*table, "clef_dot_reach_deg", t.header.clef_dot_reach_deg);
    t.header.key_run_min_width_deg =
        value_of<double>(*table, "key_run_min_width_deg", t.header.key_run_min_width_deg);
    t.header.key_run_max_width_deg =
        value_of<double>(*table, "key_run_max_width_deg", t.header.key_run_max_width_deg);
    t.header.key_min_height_deg =
        value_of<double>(*table, "key_min_height_deg", t.header.key_min_height_deg);
    t.header.key_max_height_deg =
        value_of<double>(*table, "key_max_height_deg", t.header.key_max_height_deg);
    t.header.key_max_accidentals =
        value_of<double>(*table, "key_max_accidentals", t.header.key_max_accidentals);
    t.header.barline_like_width_deg =
        value_of<double>(*table, "barline_like_width_deg", t.header.barline_like_width_deg);
    t.header.barline_like_height_deg =
        value_of<double>(*table, "barline_like_height_deg", t.header.barline_like_height_deg);
    t.header.item_staff_tol_deg =
        value_of<double>(*table, "header_item_staff_tol_deg", t.header.item_staff_tol_deg);
    t.header.timesig_run_min_width_deg =
        value_of<double>(*table, "timesig_run_min_width_deg", t.header.timesig_run_min_width_deg);
    t.header.timesig_run_max_width_deg =
        value_of<double>(*table, "timesig_run_max_width_deg", t.header.timesig_run_max_width_deg);
    t.header.timesig_min_height_deg =
        value_of<double>(*table, "timesig_min_height_deg", t.header.timesig_min_height_deg);
    t.header.timesig_max_height_deg =
        value_of<double>(*table, "timesig_max_height_deg", t.header.timesig_max_height_deg);

    // marks.cpp
    t.marks.bar_coverage = value_of<double>(*table, "mark_bar_coverage", t.marks.bar_coverage);
    t.marks.bar_column_merge_px =
        value_of<int>(*table, "mark_bar_column_merge_px", t.marks.bar_column_merge_px);
    t.marks.repeat_gap_deg =
        value_of<double>(*table, "mark_repeat_gap_deg", t.marks.repeat_gap_deg);
    t.marks.repeat_dot_row_tol_deg =
        value_of<double>(*table, "mark_repeat_dot_row_tol_deg", t.marks.repeat_dot_row_tol_deg);
    t.marks.repeat_dot_reach_deg =
        value_of<double>(*table, "mark_repeat_dot_reach_deg", t.marks.repeat_dot_reach_deg);
    t.marks.boundary_tol_deg =
        value_of<double>(*table, "mark_boundary_tol_deg", t.marks.boundary_tol_deg);
    t.marks.thick_line_deg =
        value_of<double>(*table, "mark_thick_line_deg", t.marks.thick_line_deg);
    t.marks.text_digit_accept =
        value_of<double>(*table, "mark_text_digit_accept", t.marks.text_digit_accept);
    t.marks.beat_type_digit_accept =
        value_of<double>(*table, "mark_beat_type_digit_accept", t.marks.beat_type_digit_accept);
    t.marks.stroke_peak_ratio =
        value_of<double>(*table, "mark_stroke_peak_ratio", t.marks.stroke_peak_ratio);
    t.marks.stroke_merge_px =
        value_of<int>(*table, "mark_stroke_merge_px", t.marks.stroke_merge_px);
    t.marks.stroke_min_width_deg =
        value_of<double>(*table, "mark_stroke_min_width_deg", t.marks.stroke_min_width_deg);
    t.marks.stroke_max_width_deg =
        value_of<double>(*table, "mark_stroke_max_width_deg", t.marks.stroke_max_width_deg);
    t.marks.stroke_pair_gap_deg =
        value_of<double>(*table, "mark_stroke_pair_gap_deg", t.marks.stroke_pair_gap_deg);
    t.marks.stroke_align_tol_deg =
        value_of<double>(*table, "mark_stroke_align_tol_deg", t.marks.stroke_align_tol_deg);
    t.marks.stroke_offset_min_deg =
        value_of<double>(*table, "mark_stroke_offset_min_deg", t.marks.stroke_offset_min_deg);
    t.marks.text_band_up_deg =
        value_of<double>(*table, "mark_text_band_up_deg", t.marks.text_band_up_deg);
    t.marks.text_band_gap_deg =
        value_of<double>(*table, "mark_text_band_gap_deg", t.marks.text_band_gap_deg);
    t.marks.text_glyph_min_height_deg = value_of<double>(
        *table, "mark_text_glyph_min_height_deg", t.marks.text_glyph_min_height_deg);
    t.marks.text_glyph_max_height_deg = value_of<double>(
        *table, "mark_text_glyph_max_height_deg", t.marks.text_glyph_max_height_deg);
    t.marks.text_glyph_min_aspect = value_of<double>(
        *table, "mark_text_glyph_min_aspect", t.marks.text_glyph_min_aspect);
    t.marks.text_glyph_max_aspect = value_of<double>(
        *table, "mark_text_glyph_max_aspect", t.marks.text_glyph_max_aspect);
    t.marks.text_glyph_min_area_deg2 = value_of<double>(
        *table, "mark_text_glyph_min_area_deg2", t.marks.text_glyph_min_area_deg2);
    t.marks.text_token_gap_deg =
        value_of<double>(*table, "mark_text_token_gap_deg", t.marks.text_token_gap_deg);
    t.marks.x_times_back_deg =
        value_of<double>(*table, "mark_x_times_back_deg", t.marks.x_times_back_deg);
    t.marks.x_times_forward_deg =
        value_of<double>(*table, "mark_x_times_forward_deg", t.marks.x_times_forward_deg);
    t.marks.ending_bracket_min_width_deg = value_of<double>(
        *table, "mark_ending_bracket_min_width_deg", t.marks.ending_bracket_min_width_deg);
    t.marks.ending_bracket_max_height_deg = value_of<double>(
        *table, "mark_ending_bracket_max_height_deg", t.marks.ending_bracket_max_height_deg);
    t.marks.ending_bracket_min_thin_ratio = value_of<int>(
        *table, "mark_ending_bracket_min_thin_ratio", t.marks.ending_bracket_min_thin_ratio);
    t.marks.ending_bracket_min_lift_deg = value_of<double>(
        *table, "mark_ending_bracket_min_lift_deg", t.marks.ending_bracket_min_lift_deg);
    t.marks.ending_hook_min_drop_deg = value_of<double>(
        *table, "mark_ending_hook_min_drop_deg", t.marks.ending_hook_min_drop_deg);
    t.marks.ending_hook_max_width_deg = value_of<double>(
        *table, "mark_ending_hook_max_width_deg", t.marks.ending_hook_max_width_deg);
    t.marks.ending_pass_search_deg = value_of<double>(
        *table, "mark_ending_pass_search_deg", t.marks.ending_pass_search_deg);
    t.marks.navigation_min_glyphs = value_of<int>(
        *table, "mark_navigation_min_glyphs", t.marks.navigation_min_glyphs);
    t.marks.navigation_min_width_deg = value_of<double>(
        *table, "mark_navigation_min_width_deg", t.marks.navigation_min_width_deg);
    t.marks.printed_anchor_exclude_deg = value_of<double>(
        *table, "mark_printed_anchor_exclude_deg", t.marks.printed_anchor_exclude_deg);

    // printed_chain.cpp：印刷小节号
    t.printed.band_min_deg =
        value_of<double>(*table, "printed_band_min_deg", t.printed.band_min_deg);
    t.printed.band_max_deg =
        value_of<double>(*table, "printed_band_max_deg", t.printed.band_max_deg);
    t.printed.search_min_deg =
        value_of<double>(*table, "printed_search_min_deg", t.printed.search_min_deg);
    t.printed.search_max_deg =
        value_of<double>(*table, "printed_search_max_deg", t.printed.search_max_deg);
    t.printed.anchor_tol_deg =
        value_of<double>(*table, "printed_anchor_tol_deg", t.printed.anchor_tol_deg);
    t.printed.glyph_min_height_deg = value_of<double>(
        *table, "printed_glyph_min_height_deg", t.printed.glyph_min_height_deg);
    t.printed.glyph_max_height_deg = value_of<double>(
        *table, "printed_glyph_max_height_deg", t.printed.glyph_max_height_deg);
    t.printed.glyph_search_min_height_deg = value_of<double>(
        *table, "printed_glyph_search_min_height_deg", t.printed.glyph_search_min_height_deg);
    t.printed.glyph_search_max_height_deg = value_of<double>(
        *table, "printed_glyph_search_max_height_deg", t.printed.glyph_search_max_height_deg);
    t.printed.glyph_min_aspect =
        value_of<double>(*table, "printed_glyph_min_aspect", t.printed.glyph_min_aspect);
    t.printed.glyph_max_aspect =
        value_of<double>(*table, "printed_glyph_max_aspect", t.printed.glyph_max_aspect);
    t.printed.glyph_min_area_deg2 = value_of<double>(
        *table, "printed_glyph_min_area_deg2", t.printed.glyph_min_area_deg2);
    t.printed.merge_gap_deg =
        value_of<double>(*table, "printed_merge_gap_deg", t.printed.merge_gap_deg);
    t.printed.merge_dy_deg =
        value_of<double>(*table, "printed_merge_dy_deg", t.printed.merge_dy_deg);
    t.printed.merge_dh_ratio =
        value_of<double>(*table, "printed_merge_dh_ratio", t.printed.merge_dh_ratio);
    t.printed.max_digits = value_of<int>(*table, "printed_max_digits", t.printed.max_digits);
    t.printed.digit_accept =
        value_of<double>(*table, "printed_digit_accept", t.printed.digit_accept);
    t.printed.digit_margin =
        value_of<double>(*table, "printed_digit_margin", t.printed.digit_margin);
    t.printed.first_cell_inset_deg = value_of<double>(
        *table, "printed_first_cell_inset_deg", t.printed.first_cell_inset_deg);
    t.printed.video_band_min_deg = value_of<double>(
        *table, "video_printed_band_min_deg", t.printed.video_band_min_deg);
    t.printed.video_glyph_min_height_deg = value_of<double>(
        *table, "video_printed_glyph_min_height_deg", t.printed.video_glyph_min_height_deg);
    t.printed.video_glyph_max_height_deg = value_of<double>(
        *table, "video_printed_glyph_max_height_deg", t.printed.video_glyph_max_height_deg);
    t.printed.video_digit_accept = value_of<double>(
        *table, "video_printed_digit_accept", t.printed.video_digit_accept);
    t.printed.video_merge_gap_deg = value_of<double>(
        *table, "video_printed_merge_gap_deg", t.printed.video_merge_gap_deg);
    t.printed.video_merge_dy_deg = value_of<double>(
        *table, "video_printed_merge_dy_deg", t.printed.video_merge_dy_deg);
    t.printed.video_merge_dh_ratio = value_of<double>(
        *table, "video_printed_merge_dh_ratio", t.printed.video_merge_dh_ratio);
    t.printed.video_anchor_tol_deg = value_of<double>(
        *table, "video_printed_anchor_tol_deg", t.printed.video_anchor_tol_deg);

    // printed_chain.cpp：多小节休止计数
    t.count.band_up_deg = value_of<double>(*table, "count_band_up_deg", t.count.band_up_deg);
    t.count.band_bottom_deg =
        value_of<double>(*table, "count_band_bottom_deg", t.count.band_bottom_deg);
    t.count.digit_min_height_deg = value_of<double>(
        *table, "count_digit_min_height_deg", t.count.digit_min_height_deg);
    t.count.digit_max_height_deg = value_of<double>(
        *table, "count_digit_max_height_deg", t.count.digit_max_height_deg);
    t.count.digit_min_aspect = value_of<double>(
        *table, "count_digit_min_aspect", t.count.digit_min_aspect);
    t.count.digit_max_aspect = value_of<double>(
        *table, "count_digit_max_aspect", t.count.digit_max_aspect);
    t.count.digit_accept =
        value_of<double>(*table, "count_digit_accept", t.count.digit_accept);
    t.count.hole_centroid_tol =
        value_of<double>(*table, "count_hole_centroid_tol", t.count.hole_centroid_tol);
    t.count.bottom_clear_px =
        value_of<int>(*table, "count_bottom_clear_px", t.count.bottom_clear_px);
    t.count.merge_gap_deg =
        value_of<double>(*table, "count_merge_gap_deg", t.count.merge_gap_deg);
    t.count.merge_dy_deg =
        value_of<double>(*table, "count_merge_dy_deg", t.count.merge_dy_deg);
    t.count.merge_dh_ratio =
        value_of<double>(*table, "count_merge_dh_ratio", t.count.merge_dh_ratio);
    t.count.max_digits = value_of<int>(*table, "count_max_digits", t.count.max_digits);
    t.count.bar_min_coverage =
        value_of<double>(*table, "count_bar_min_coverage", t.count.bar_min_coverage);
    t.count.bar_min_run_ratio =
        value_of<double>(*table, "count_bar_min_run_ratio", t.count.bar_min_run_ratio);
    t.count.bar_min_thickness_deg = value_of<double>(
        *table, "count_bar_min_thickness_deg", t.count.bar_min_thickness_deg);
    t.count.bar_row_pad_px =
        value_of<int>(*table, "count_bar_row_pad_px", t.count.bar_row_pad_px);
    t.count.line_row_pad_px =
        value_of<int>(*table, "count_line_row_pad_px", t.count.line_row_pad_px);
    t.count.video_cut_ratio =
        value_of<double>(*table, "video_count_cut_ratio", t.count.video_cut_ratio);
    t.count.video_merge_gap_deg =
        value_of<double>(*table, "video_count_merge_gap_deg", t.count.video_merge_gap_deg);
    t.count.video_merge_dy_deg =
        value_of<double>(*table, "video_count_merge_dy_deg", t.count.video_merge_dy_deg);
    t.count.video_merge_dh_ratio =
        value_of<double>(*table, "video_count_merge_dh_ratio", t.count.video_merge_dh_ratio);
    t.count.video_bar_min_coverage = value_of<double>(
        *table, "video_count_bar_min_coverage", t.count.video_bar_min_coverage);
    t.count.video_bar_min_run_ratio = value_of<double>(
        *table, "video_count_bar_min_run_ratio", t.count.video_bar_min_run_ratio);
    t.count.video_bar_min_thickness_deg = value_of<double>(
        *table, "video_count_bar_min_thickness_deg", t.count.video_bar_min_thickness_deg);
    return options;
}

}  // namespace aiaomr::skeleton
