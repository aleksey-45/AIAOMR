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
    SkeletonOptions options;
    const common::Json* flat = section(config);
    if (flat == nullptr) {
        return options;
    }
    load_layout_options(options, *flat);
    return options;
}


}  // namespace aiaomr::skeleton
