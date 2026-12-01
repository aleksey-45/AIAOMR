#include "aiaomr/skeleton/api.hpp"

// [skeleton] 段 → SkeletonOptions/SkeletonThresholds 的映射；与 configs/skeleton.toml 的键
// 一一对应。配置按键的消费方嵌套成 [skeleton.<module>] 子段（common/lines/split/crop/header/
// marks/printed/count/video）；查找时嵌套段优先，旧扁平 [skeleton] 同名键作 fallback（兼容
// 旧配置）。缺键/坏类型回退默认值（默认值 = M2 层内常量），未知键忽略（与 purify 一致）。
// keep_crop_sub_images 是运行期选项（CLI 按 dump/review 设置），不对应 TOML 键。

namespace aiaomr::skeleton {
namespace {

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

// 键查找：优先嵌套子段，缺键时回退旧扁平 [skeleton] 同名键。子段里键存在但类型坏时按
// 回退默认处理（不再往下找扁平键），与单段解析的坏类型语义一致。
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
    options.video_scale = root.get<bool>("video_scale", options.video_scale);

    // 反复圆点（split/marks 共用）
    const Reader common{subsection(flat, "common"), flat};
    t.common.repeat_dot_max_deg =
        common.get<double>("repeat_dot_max_deg", t.common.repeat_dot_max_deg);
    t.common.repeat_dot_min_area =
        common.get<int>("repeat_dot_min_area", t.common.repeat_dot_min_area);

    // lines.cpp
    const Reader lines{subsection(flat, "lines"), flat};
    t.lines.staff_lines = lines.get<int>("staff_lines", t.lines.staff_lines);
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
    t.split.bar_cluster_gap_px =
        split.get<int>("bar_cluster_gap_px", t.split.bar_cluster_gap_px);
    t.split.min_measure_width_px =
        split.get<int>("min_measure_width_px", t.split.min_measure_width_px);
    t.split.repeat_reach_deg = split.get<double>("repeat_reach_deg", t.split.repeat_reach_deg);
    t.split.repeat_dot_row_tol_deg =
        split.get<double>("repeat_dot_row_tol_deg", t.split.repeat_dot_row_tol_deg);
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
    t.crop.max_crop_px = crop.get<int>("max_crop_px", t.crop.max_crop_px);

    // meta.cpp：系统 header
    const Reader header{subsection(flat, "header"), flat};
    t.header.region_ratio = header.get<double>("header_region_ratio", t.header.region_ratio);
    t.header.left_run_min_px =
        header.get<int>("header_left_run_min_px", t.header.left_run_min_px);
    t.header.band_pad_deg = header.get<double>("header_band_pad_deg", t.header.band_pad_deg);
    t.header.window_deg = header.get<double>("header_window_deg", t.header.window_deg);
    t.header.start_gap_deg = header.get<double>("header_start_gap_deg", t.header.start_gap_deg);
    t.header.join_gap_deg = header.get<double>("header_join_gap_deg", t.header.join_gap_deg);
    t.header.end_pad_deg = header.get<double>("header_end_pad_deg", t.header.end_pad_deg);
    t.header.block_min_area_deg2 =
        header.get<double>("header_block_min_area_deg2", t.header.block_min_area_deg2);
    t.header.line_row_pad_px =
        header.get<int>("header_line_row_pad_px", t.header.line_row_pad_px);
    t.header.clef_min_width_deg =
        header.get<double>("clef_min_width_deg", t.header.clef_min_width_deg);
    t.header.clef_max_width_deg =
        header.get<double>("clef_max_width_deg", t.header.clef_max_width_deg);
    t.header.clef_min_height_deg =
        header.get<double>("clef_min_height_deg", t.header.clef_min_height_deg);
    t.header.clef_dot_max_deg =
        header.get<double>("clef_dot_max_deg", t.header.clef_dot_max_deg);
    t.header.clef_dot_min_height_deg =
        header.get<double>("clef_dot_min_height_deg", t.header.clef_dot_min_height_deg);
    t.header.clef_dot_min_area =
        header.get<int>("clef_dot_min_area", t.header.clef_dot_min_area);
    t.header.clef_dot_reach_deg =
        header.get<double>("clef_dot_reach_deg", t.header.clef_dot_reach_deg);
    t.header.key_run_min_width_deg =
        header.get<double>("key_run_min_width_deg", t.header.key_run_min_width_deg);
    t.header.key_run_max_width_deg =
        header.get<double>("key_run_max_width_deg", t.header.key_run_max_width_deg);
    t.header.key_min_height_deg =
        header.get<double>("key_min_height_deg", t.header.key_min_height_deg);
    t.header.key_max_height_deg =
        header.get<double>("key_max_height_deg", t.header.key_max_height_deg);
    t.header.key_max_accidentals =
        header.get<double>("key_max_accidentals", t.header.key_max_accidentals);
    t.header.barline_like_width_deg =
        header.get<double>("barline_like_width_deg", t.header.barline_like_width_deg);
    t.header.barline_like_height_deg =
        header.get<double>("barline_like_height_deg", t.header.barline_like_height_deg);
    t.header.item_staff_tol_deg =
        header.get<double>("header_item_staff_tol_deg", t.header.item_staff_tol_deg);
    t.header.timesig_run_min_width_deg =
        header.get<double>("timesig_run_min_width_deg", t.header.timesig_run_min_width_deg);
    t.header.timesig_run_max_width_deg =
        header.get<double>("timesig_run_max_width_deg", t.header.timesig_run_max_width_deg);
    t.header.timesig_min_height_deg =
        header.get<double>("timesig_min_height_deg", t.header.timesig_min_height_deg);
    t.header.timesig_max_height_deg =
        header.get<double>("timesig_max_height_deg", t.header.timesig_max_height_deg);
    t.header.change_digit_accept =
        header.get<double>("change_digit_accept", t.header.change_digit_accept);
}

void load_marks_options(SkeletonOptions& options, const common::Json& flat) {
    SkeletonThresholds& t = options.thresholds;
    // marks.cpp
    const Reader marks{subsection(flat, "marks"), flat};
    t.marks.bar_coverage = marks.get<double>("mark_bar_coverage", t.marks.bar_coverage);
    t.marks.bar_column_merge_px =
        marks.get<int>("mark_bar_column_merge_px", t.marks.bar_column_merge_px);
    t.marks.repeat_gap_deg = marks.get<double>("mark_repeat_gap_deg", t.marks.repeat_gap_deg);
    t.marks.repeat_dot_row_tol_deg =
        marks.get<double>("mark_repeat_dot_row_tol_deg", t.marks.repeat_dot_row_tol_deg);
    t.marks.repeat_dot_reach_deg =
        marks.get<double>("mark_repeat_dot_reach_deg", t.marks.repeat_dot_reach_deg);
    t.marks.boundary_tol_deg =
        marks.get<double>("mark_boundary_tol_deg", t.marks.boundary_tol_deg);
    t.marks.thick_line_deg = marks.get<double>("mark_thick_line_deg", t.marks.thick_line_deg);
    t.marks.text_digit_accept =
        marks.get<double>("mark_text_digit_accept", t.marks.text_digit_accept);
    t.marks.beat_type_digit_accept =
        marks.get<double>("mark_beat_type_digit_accept", t.marks.beat_type_digit_accept);
    t.marks.stroke_peak_ratio =
        marks.get<double>("mark_stroke_peak_ratio", t.marks.stroke_peak_ratio);
    t.marks.stroke_merge_px = marks.get<int>("mark_stroke_merge_px", t.marks.stroke_merge_px);
    t.marks.stroke_min_width_deg =
        marks.get<double>("mark_stroke_min_width_deg", t.marks.stroke_min_width_deg);
    t.marks.stroke_max_width_deg =
        marks.get<double>("mark_stroke_max_width_deg", t.marks.stroke_max_width_deg);
    t.marks.stroke_pair_gap_deg =
        marks.get<double>("mark_stroke_pair_gap_deg", t.marks.stroke_pair_gap_deg);
    t.marks.stroke_align_tol_deg =
        marks.get<double>("mark_stroke_align_tol_deg", t.marks.stroke_align_tol_deg);
    t.marks.text_band_up_deg =
        marks.get<double>("mark_text_band_up_deg", t.marks.text_band_up_deg);
    t.marks.text_band_gap_deg =
        marks.get<double>("mark_text_band_gap_deg", t.marks.text_band_gap_deg);
    t.marks.text_glyph_min_height_deg =
        marks.get<double>("mark_text_glyph_min_height_deg", t.marks.text_glyph_min_height_deg);
    t.marks.text_glyph_max_height_deg =
        marks.get<double>("mark_text_glyph_max_height_deg", t.marks.text_glyph_max_height_deg);
    t.marks.text_glyph_min_aspect =
        marks.get<double>("mark_text_glyph_min_aspect", t.marks.text_glyph_min_aspect);
    t.marks.text_glyph_max_aspect =
        marks.get<double>("mark_text_glyph_max_aspect", t.marks.text_glyph_max_aspect);
    t.marks.text_glyph_min_area_deg2 =
        marks.get<double>("mark_text_glyph_min_area_deg2", t.marks.text_glyph_min_area_deg2);
    t.marks.text_token_gap_deg =
        marks.get<double>("mark_text_token_gap_deg", t.marks.text_token_gap_deg);
    t.marks.x_times_back_deg =
        marks.get<double>("mark_x_times_back_deg", t.marks.x_times_back_deg);
    t.marks.x_times_forward_deg =
        marks.get<double>("mark_x_times_forward_deg", t.marks.x_times_forward_deg);
    t.marks.ending_bracket_min_width_deg = marks.get<double>(
        "mark_ending_bracket_min_width_deg", t.marks.ending_bracket_min_width_deg);
    t.marks.ending_bracket_max_height_deg = marks.get<double>(
        "mark_ending_bracket_max_height_deg", t.marks.ending_bracket_max_height_deg);
    t.marks.ending_bracket_min_thin_ratio = marks.get<int>(
        "mark_ending_bracket_min_thin_ratio", t.marks.ending_bracket_min_thin_ratio);
    t.marks.ending_bracket_min_lift_deg = marks.get<double>(
        "mark_ending_bracket_min_lift_deg", t.marks.ending_bracket_min_lift_deg);
    t.marks.ending_hook_min_drop_deg = marks.get<double>(
        "mark_ending_hook_min_drop_deg", t.marks.ending_hook_min_drop_deg);
    t.marks.ending_hook_max_width_deg = marks.get<double>(
        "mark_ending_hook_max_width_deg", t.marks.ending_hook_max_width_deg);
    t.marks.ending_pass_search_deg = marks.get<double>(
        "mark_ending_pass_search_deg", t.marks.ending_pass_search_deg);
    t.marks.navigation_min_glyphs =
        marks.get<int>("mark_navigation_min_glyphs", t.marks.navigation_min_glyphs);
    t.marks.navigation_min_width_deg = marks.get<double>(
        "mark_navigation_min_width_deg", t.marks.navigation_min_width_deg);
    t.marks.printed_anchor_exclude_deg = marks.get<double>(
        "mark_printed_anchor_exclude_deg", t.marks.printed_anchor_exclude_deg);
}

void load_printed_options(SkeletonOptions& options, const common::Json& flat) {
    SkeletonThresholds& t = options.thresholds;
    // printed_chain.cpp：印刷小节号
    const Reader printed{subsection(flat, "printed"), flat};
    t.printed.band_min_deg = printed.get<double>("printed_band_min_deg", t.printed.band_min_deg);
    t.printed.band_max_deg = printed.get<double>("printed_band_max_deg", t.printed.band_max_deg);
    t.printed.search_min_deg =
        printed.get<double>("printed_search_min_deg", t.printed.search_min_deg);
    t.printed.search_max_deg =
        printed.get<double>("printed_search_max_deg", t.printed.search_max_deg);
    t.printed.anchor_tol_deg =
        printed.get<double>("printed_anchor_tol_deg", t.printed.anchor_tol_deg);
    t.printed.glyph_min_height_deg =
        printed.get<double>("printed_glyph_min_height_deg", t.printed.glyph_min_height_deg);
    t.printed.glyph_max_height_deg =
        printed.get<double>("printed_glyph_max_height_deg", t.printed.glyph_max_height_deg);
    t.printed.glyph_search_min_height_deg = printed.get<double>(
        "printed_glyph_search_min_height_deg", t.printed.glyph_search_min_height_deg);
    t.printed.glyph_search_max_height_deg = printed.get<double>(
        "printed_glyph_search_max_height_deg", t.printed.glyph_search_max_height_deg);
    t.printed.glyph_min_aspect =
        printed.get<double>("printed_glyph_min_aspect", t.printed.glyph_min_aspect);
    t.printed.glyph_max_aspect =
        printed.get<double>("printed_glyph_max_aspect", t.printed.glyph_max_aspect);
    t.printed.glyph_min_area_deg2 =
        printed.get<double>("printed_glyph_min_area_deg2", t.printed.glyph_min_area_deg2);
    t.printed.merge_gap_deg =
        printed.get<double>("printed_merge_gap_deg", t.printed.merge_gap_deg);
    t.printed.merge_dy_deg = printed.get<double>("printed_merge_dy_deg", t.printed.merge_dy_deg);
    t.printed.merge_dh_ratio =
        printed.get<double>("printed_merge_dh_ratio", t.printed.merge_dh_ratio);
    t.printed.max_digits = printed.get<int>("printed_max_digits", t.printed.max_digits);
    t.printed.digit_accept = printed.get<double>("printed_digit_accept", t.printed.digit_accept);
    t.printed.digit_margin = printed.get<double>("printed_digit_margin", t.printed.digit_margin);
    t.printed.first_cell_inset_deg = printed.get<double>(
        "printed_first_cell_inset_deg", t.printed.first_cell_inset_deg);
    // V 行排序 key 合理性（行首印刷号当排序 key；误读号过滤）。
    t.printed.sort_key_median_ratio = printed.get<double>(
        "printed_sort_key_median_ratio", t.printed.sort_key_median_ratio);
    t.printed.sort_key_chain_jump_ratio = printed.get<double>(
        "printed_sort_key_chain_jump_ratio", t.printed.sort_key_chain_jump_ratio);
}

void load_count_options(SkeletonOptions& options, const common::Json& flat) {
    SkeletonThresholds& t = options.thresholds;
    // printed_chain.cpp：多小节休止计数
    const Reader count{subsection(flat, "count"), flat};
    t.count.band_up_deg = count.get<double>("count_band_up_deg", t.count.band_up_deg);
    t.count.band_bottom_deg = count.get<double>("count_band_bottom_deg", t.count.band_bottom_deg);
    t.count.digit_min_height_deg =
        count.get<double>("count_digit_min_height_deg", t.count.digit_min_height_deg);
    t.count.digit_max_height_deg =
        count.get<double>("count_digit_max_height_deg", t.count.digit_max_height_deg);
    t.count.digit_min_aspect =
        count.get<double>("count_digit_min_aspect", t.count.digit_min_aspect);
    t.count.digit_max_aspect =
        count.get<double>("count_digit_max_aspect", t.count.digit_max_aspect);
    t.count.digit_accept = count.get<double>("count_digit_accept", t.count.digit_accept);
    t.count.hole_centroid_tol =
        count.get<double>("count_hole_centroid_tol", t.count.hole_centroid_tol);
    t.count.bottom_clear_px = count.get<int>("count_bottom_clear_px", t.count.bottom_clear_px);
    t.count.merge_gap_deg = count.get<double>("count_merge_gap_deg", t.count.merge_gap_deg);
    t.count.merge_dy_deg = count.get<double>("count_merge_dy_deg", t.count.merge_dy_deg);
    t.count.merge_dh_ratio = count.get<double>("count_merge_dh_ratio", t.count.merge_dh_ratio);
    t.count.max_digits = count.get<int>("count_max_digits", t.count.max_digits);
    t.count.bar_min_coverage =
        count.get<double>("count_bar_min_coverage", t.count.bar_min_coverage);
    t.count.bar_min_run_ratio =
        count.get<double>("count_bar_min_run_ratio", t.count.bar_min_run_ratio);
    t.count.bar_min_thickness_deg =
        count.get<double>("count_bar_min_thickness_deg", t.count.bar_min_thickness_deg);
    t.count.bar_max_glyph_ratio =
        count.get<double>("count_bar_max_glyph_ratio", t.count.bar_max_glyph_ratio);
    t.count.bar_row_pad_px = count.get<int>("count_bar_row_pad_px", t.count.bar_row_pad_px);
    t.count.line_row_pad_px = count.get<int>("count_line_row_pad_px", t.count.line_row_pad_px);
}

void load_video_options(SkeletonOptions& options, const common::Json& flat) {
    SkeletonThresholds& t = options.thresholds;
    // printed_chain.cpp：V 类视频尺度（印刷号 + 多小节计数，同属 [skeleton.video]）
    const Reader video{subsection(flat, "video"), flat};
    t.printed.video_band_min_deg =
        video.get<double>("video_printed_band_min_deg", t.printed.video_band_min_deg);
    t.printed.video_glyph_min_height_deg = video.get<double>(
        "video_printed_glyph_min_height_deg", t.printed.video_glyph_min_height_deg);
    t.printed.video_glyph_max_height_deg = video.get<double>(
        "video_printed_glyph_max_height_deg", t.printed.video_glyph_max_height_deg);
    t.printed.video_digit_accept =
        video.get<double>("video_printed_digit_accept", t.printed.video_digit_accept);
    t.printed.video_merge_gap_deg =
        video.get<double>("video_printed_merge_gap_deg", t.printed.video_merge_gap_deg);
    t.printed.video_merge_dy_deg =
        video.get<double>("video_printed_merge_dy_deg", t.printed.video_merge_dy_deg);
    t.printed.video_merge_dh_ratio =
        video.get<double>("video_printed_merge_dh_ratio", t.printed.video_merge_dh_ratio);
    t.printed.video_anchor_tol_deg =
        video.get<double>("video_printed_anchor_tol_deg", t.printed.video_anchor_tol_deg);
    // V 浅灰/粘连号补救（默认开启；[skeleton.video] 的键与 struct 默认值保持一致）。
    t.printed.video_relaxed_number_cut = video.get<bool>(
        "video_printed_relaxed_number_cut", t.printed.video_relaxed_number_cut);
    t.printed.video_local_cut_offset = video.get<double>(
        "video_printed_local_cut_offset", t.printed.video_local_cut_offset);
    t.printed.video_local_cut_max_raise = video.get<double>(
        "video_printed_local_cut_max_raise", t.printed.video_local_cut_max_raise);
    t.printed.video_local_cut_min = video.get<double>(
        "video_printed_local_cut_min", t.printed.video_local_cut_min);
    t.printed.video_local_cut_max = video.get<double>(
        "video_printed_local_cut_max", t.printed.video_local_cut_max);
    t.printed.video_split_merged_digits = video.get<bool>(
        "video_printed_split_merged_digits", t.printed.video_split_merged_digits);
    t.printed.video_merged_digit_min_aspect = video.get<double>(
        "video_printed_merged_min_aspect", t.printed.video_merged_digit_min_aspect);
    t.printed.video_merged_digit_max_aspect = video.get<double>(
        "video_printed_merged_max_aspect", t.printed.video_merged_digit_max_aspect);
    t.printed.video_merged_digit_window_min_ratio = video.get<double>(
        "video_printed_merged_window_min_ratio",
        t.printed.video_merged_digit_window_min_ratio);
    t.printed.video_merged_digit_window_max_ratio = video.get<double>(
        "video_printed_merged_window_max_ratio",
        t.printed.video_merged_digit_window_max_ratio);
    t.printed.video_merged_digit_valley_ratio = video.get<double>(
        "video_printed_merged_valley_ratio", t.printed.video_merged_digit_valley_ratio);
    t.printed.video_merged_digit_max_digits = video.get<int>(
        "video_printed_merged_max_digits", t.printed.video_merged_digit_max_digits);
    t.printed.video_recovered_digit_margin = video.get<double>(
        "video_printed_recovered_digit_margin", t.printed.video_recovered_digit_margin);
    t.printed.video_recovered_center_gap_deg = video.get<double>(
        "video_printed_recovered_center_gap_deg", t.printed.video_recovered_center_gap_deg);
    t.count.video_cut_ratio =
        video.get<double>("video_count_cut_ratio", t.count.video_cut_ratio);
    t.count.video_merge_gap_deg =
        video.get<double>("video_count_merge_gap_deg", t.count.video_merge_gap_deg);
    t.count.video_merge_dy_deg =
        video.get<double>("video_count_merge_dy_deg", t.count.video_merge_dy_deg);
    t.count.video_merge_dh_ratio =
        video.get<double>("video_count_merge_dh_ratio", t.count.video_merge_dh_ratio);
    t.count.video_bar_min_coverage = video.get<double>("video_count_bar_min_coverage",
                                                      t.count.video_bar_min_coverage);
    t.count.video_bar_min_run_ratio = video.get<double>("video_count_bar_min_run_ratio",
                                                        t.count.video_bar_min_run_ratio);
    t.count.video_bar_min_thickness_deg = video.get<double>(
        "video_count_bar_min_thickness_deg", t.count.video_bar_min_thickness_deg);
}

}  // namespace

Result<SkeletonOptions> load_options(const common::Json& config) {
    SkeletonOptions options;
    const common::Json* flat = section(config);
    if (flat == nullptr) {
        return options;
    }
    load_layout_options(options, *flat);
    load_marks_options(options, *flat);
    load_printed_options(options, *flat);
    load_count_options(options, *flat);
    load_video_options(options, *flat);
    return options;
}


}  // namespace aiaomr::skeleton