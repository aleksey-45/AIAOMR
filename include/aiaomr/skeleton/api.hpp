#pragma once

// skeleton 层公共 API（M2）：读全局结构、切系统/小节、产出可交付给 measure 的小节裁片。
// 本层只读件裁图与结构信息，不读音符；判不准返回 warning/空值，不猜。

#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::skeleton {

using common::Result;

enum class Clef { kBass, kTreble, kUnknown };

struct TimeSignature {
    int measure{0};   // 显示格/小节号，1 起
    int beats{0};
    int beat_type{0};
};

struct KeySignature {
    int measure{0};
    int fifths{0};    // -7..7
    bool major{true};
};

struct ClefChange {
    int measure{0};
    Clef clef{Clef::kUnknown};
};

enum class BarlineKind {
    kSingle,
    kDouble,
    kFinal,
    kRepeatStart,
    kRepeatEnd,
    kRepeatBoth,
};

// 小节线属于显示格的哪一侧：start=该格左缘（反复段起始的 |:），end=该格右缘（绝大多数小节线）。
// measure 的语义始终是"该 boundary 所属的显示格"：start 于是 = 反复段首格，end = 本格末尾。
enum class BarlineSide { kStart, kEnd };

struct BarlineMark {
    int measure{0};
    BarlineKind kind{BarlineKind::kSingle};
    BarlineSide side{BarlineSide::kEnd};
};

// 反复次数 xN；times=0 表示看到了记号但次数不可读。
struct RepeatMark {
    int measure{0};
    int times{0};
};

// volta/ending：from..to 为显示格范围，pass=1/2/...；0=不可读。
struct EndingMark {
    int from_measure{0};
    int to_measure{0};
    int pass{0};
};

enum class NavigationKind { kSegno, kCoda, kFine, kDc, kDs, kToCoda };

struct NavigationMark {
    int measure{0};
    NavigationKind kind{NavigationKind::kSegno};
};

struct MultiRestMark {
    // 注意语义与 BarlineMark.measure 不同：有多小节计数时这里存**印刷小节号**
    // （首个小节，如 1/14/30）；印刷号不可读时退回显示格 index。M4 展开以
    // MeasureCrop.multi_rest_count 为准，本表只作结构记录/报告。
    int first_measure{0};
    int count{1};           // 该格代表的小节数
};

struct SystemLayout {
    int index{0};            // 全曲 1 起
    int page{0};             // PurifiedSet page index（0 起）
    common::Rect band;       // 页面坐标：系统上下界
    float deg{0.0f};         // 谱线间距（页面像素）
    std::vector<float> staff_lines;   // 五线 y（页面坐标，自上而下）
    std::vector<float> tab_lines;     // TAB 各弦 y（页面坐标，自上而下）
};

struct ScoreMeta {
    int string_count{0};
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<ClefChange> clef_changes;
    std::vector<TimeSignature> time_signatures;   // 初始 + 换拍
    std::vector<KeySignature> key_changes;
    std::vector<BarlineMark> barlines;
    std::vector<RepeatMark> repeat_counts;
    std::vector<EndingMark> endings;
    std::vector<NavigationMark> navigations;
    std::vector<MultiRestMark> multi_rests;
    std::vector<SystemLayout> systems;
};

struct MeasureCrop {
    int index{0};             // 显示格序号，1 起、跨页连续
    int printed{0};           // 印刷小节号；0=不可读/无
    int page{0};
    int system{0};            // ScoreMeta.systems 的 index
    common::Rect box;         // 页面坐标的网格框
    common::Image image;      // 交给 M3 的裁片（首格已裁掉谱号/拍号区）
    float deg{0.0f};
    std::vector<float> staff_lines;  // 相对 image 左上角的 y
    std::vector<float> tab_lines;
    int multi_rest_count{1};  // >1：该显示格代表 N 个实际小节；M4 展开
    bool header_clipped{false};
};

struct SkeletonWarning {
    std::string code;
    std::string message;
    std::optional<common::Rect> where;
};

struct SkeletonResult {
    ScoreMeta meta;
    std::vector<MeasureCrop> measures;
    std::vector<SkeletonWarning> warnings;
};

// skeleton 层可调阈值。默认值 = M2 各模块层内常量（S9 前），因此默认配置下行为不变；
// configs/skeleton.toml 的每个键在 load_options 里映射到本结构的一个字段。
// 单位约定：deg = 谱线间距（五线间距）像素；px = 页面/裁片像素；ratio/aspect 无量纲。
struct SkeletonThresholds {
    // split 与 marks 共用的反复圆点判据（同一语义，两处同值；拆分会导致行为漂移）。
    struct Common {
        double repeat_dot_max_deg{0.8};   // 圆点外接框长边上限（deg）
        int repeat_dot_min_area{6};       // 圆点连通域面积下限（px^2）
        bool operator==(const Common&) const = default;
    } common;

    // lines.cpp：五线组 + TAB 组配对。
    struct Lines {
        int staff_lines{5};               // 五线谱线数
        double line_spacing_tol{0.25};    // 等间距容差（相对中位间距）
        double tab_spacing_ratio{1.2};    // TAB 弦间距 / 五线间距 下限
        double tab_gap_min_deg{2.0};      // 五线末线到 TAB 首线的间距下限（deg）
        double tab_gap_max_deg{20.0};     // 同上上限（deg）
        bool operator==(const Lines&) const = default;
    } lines;

    // measure_split.cpp：系统内小节切分。
    struct Split {
        double staff_bar_coverage{0.90};  // 五线带竖线贯穿率下限（0..1）
        double tab_bar_coverage{0.75};    // TAB 带竖线贯穿率下限（0..1）
        double bar_cluster_gap_deg{1.5};  // 同一小节线的多根竖线合并间距（deg）
        int bar_cluster_gap_px{3};        // 合并间距的像素下限（px）
        int min_measure_width_px{3};      // 最小小节框宽（px）
        double repeat_reach_deg{1.2};     // 反复圆点相对小节线簇的搜索半径（deg）
        double repeat_dot_row_tol_deg{0.4};   // 圆点中心到 1.5/2.5deg 行的容差（deg）
        double interior_margin_deg{0.25}; // 剔除系统首尾竖线的内缩量（deg）
        double tab_band_trusted_deg{2.5}; // TAB 带可信的最小高度（deg）
        double edge_gap_deg{5.0};         // 所选带终点距右缘超过该值时补线（deg）
        double edge_take_deg{3.5};        // 补线：另一带贴右缘的容差（deg）
        double edge_clear_deg{2.0};       // 补线：与已选末条线的净距（deg）
        bool operator==(const Split&) const = default;
    } split;

    // api.cpp：裁片。
    struct Crop {
        double crop_margin_deg{0.5};          // 裁片纵向（上下）外扩，单位 deg；横向不外扩
        double boundary_trim_search_deg{1.6}; // 左右边界装饰（小节线/反复圆点）搜索窗，单位 deg
        int max_crop_px{4096};                // 裁片单边上限（px）；超出只 warning 不缩放
        bool operator==(const Crop&) const = default;
    } crop;

    // meta.cpp：系统 header（谱号/调号/拍号与 header 右缘）。
    struct Header {
        double region_ratio{0.45};            // header 搜索窗宽上限占页剩余宽度比例（0..1）
        double band_pad_deg{0.7};             // 谱带上下各留的 pad（deg）
        double window_deg{10.5};              // header 字形搜索窗宽（deg）
        double start_gap_deg{2.0};            // 首个字形离系统左边线的最大间隙（deg）
        double join_gap_deg{1.1};             // header 字形串内部水平间隙上限（deg）
        double end_pad_deg{0.4};              // 串右缘外扩 pad（deg）
        double block_min_area_deg2{0.02};     // header 墨块面积下限（deg^2）
        int line_row_pad_px{1};               // 抹谱线行时每侧多抹的像素（px）
        double clef_min_width_deg{1.2};       // 谱号宽/高下限（deg）
        double clef_max_width_deg{3.2};
        double clef_min_height_deg{3.3};
        double clef_dot_max_deg{0.9};         // 谱号圆点外接框上限（deg）
        double clef_dot_min_height_deg{0.20};
        int clef_dot_min_area{6};             // 圆点面积下限（px^2）
        double clef_dot_reach_deg{1.5};       // 圆点搜索窗：谱号右缘起（deg）
        double key_run_min_width_deg{0.2};    // 调号字形列段宽（deg）
        double key_run_max_width_deg{2.2};
        double key_min_height_deg{1.8};       // 调号字形高度带（deg）
        double key_max_height_deg{3.0};
        double key_max_accidentals{7.0};      // 调号升降号数量上限
        double barline_like_width_deg{0.5};   // 小节线形字形：宽/高（deg），终止 header 链
        double barline_like_height_deg{4.2};
        double item_staff_tol_deg{0.35};      // header 字形必须落在谱表带内的容差（deg）
        double timesig_run_min_width_deg{0.55};   // 拍号列段宽（deg）
        double timesig_run_max_width_deg{2.0};
        double timesig_min_height_deg{3.2};   // 拍号数字对高度带（deg）
        double timesig_max_height_deg{4.2};
        bool operator==(const Header&) const = default;
    } header;

    // marks.cpp：小节线/反复/xN/ending/导航判据。
    struct Marks {
        double bar_coverage{0.85};            // 结构记号小节线贯穿率下限（0..1）
        int bar_column_merge_px{2};           // 小节线列合并间隙（px）
        double repeat_gap_deg{2.0};           // 小节线簇合并间距（deg）
        double repeat_dot_row_tol_deg{0.35};  // 圆点中心到 1.5/2.5deg 行的容差（deg）
        double repeat_dot_reach_deg{1.2};     // 圆点相对线簇的搜索半径（deg）
        double boundary_tol_deg{0.8};         // 线簇中心到 box 右缘的容差（deg）
        double thick_line_deg{0.35};          // 粗线（终止线）厚度下限（deg）
        double text_digit_accept{0.75};       // 印刷小号数字模板分下限（0..1）
        double beat_type_digit_accept{0.75};  // 拍号数字模板分下限（0..1）
        double stroke_peak_ratio{0.60};       // 竖笔列投影峰值比例（0..1）
        int stroke_merge_px{2};               // 相邻竖笔列合并间隙（px）
        double stroke_min_width_deg{0.06};    // 竖笔宽度带（deg）
        double stroke_max_width_deg{0.40};
        double stroke_pair_gap_deg{0.9};      // 双笔配对最大间距（deg）
        double stroke_align_tol_deg{0.30};    // 双笔齐平容差（deg）
        double stroke_offset_min_deg{0.40};   // 还原号错位下限（deg）
        double text_band_up_deg{3.4};         // 谱表上方文字带：上界（deg）
        double text_band_gap_deg{0.5};        // 文字带下界距谱线顶（deg）
        double text_glyph_min_height_deg{0.45};   // 文字字形高度带（deg）
        double text_glyph_max_height_deg{1.80};
        double text_glyph_min_aspect{0.10};   // 文字字形宽/高带
        double text_glyph_max_aspect{1.50};
        double text_glyph_min_area_deg2{0.005};   // 文字字形面积下限（deg^2）
        double text_token_gap_deg{0.35};      // 文字 token 内字形间隙（deg）
        double x_times_back_deg{5.0};         // xN 候选区：末格右缘向左（deg）
        double x_times_forward_deg{3.0};      // xN 候选区：末格右缘向右（deg）
        double ending_bracket_min_width_deg{5.0};    // ending 括号宽度下限（deg）
        double ending_bracket_max_height_deg{1.2};   // ending 括号高度上限（deg）
        int ending_bracket_min_thin_ratio{4};        // 括号宽/厚比下限
        double ending_bracket_min_lift_deg{1.2};     // 括号中心离谱线顶下限（deg）
        double ending_hook_min_drop_deg{0.35};       // 端点钩向下最短长度（deg）
        double ending_hook_max_width_deg{0.25};      // 端点钩横向容差（deg）
        double ending_pass_search_deg{2.5};          // pass 数字搜索窗宽（deg）
        int navigation_min_glyphs{3};                // 导航候选最少字形数
        double navigation_min_width_deg{2.5};        // 导航候选最小 token 宽（deg）
        double printed_anchor_exclude_deg{2.0};      // 与格首锚点重合的排除半径（deg）
        bool operator==(const Marks&) const = default;
    } marks;

    // printed_chain.cpp：印刷小节号链（含 V 视频尺度一套）。
    struct Printed {
        double band_min_deg{0.35};            // 号底边到谱线上线的位置带（deg）
        double band_max_deg{3.00};
        double search_min_deg{0.20};          // 宽搜带（记录位置带外原因用）（deg）
        double search_max_deg{3.60};
        double anchor_tol_deg{0.50};          // 号中心到小节线的最大水平距离（deg）
        double glyph_min_height_deg{0.60};    // 印刷号字高带（deg）
        double glyph_max_height_deg{1.00};
        double glyph_search_min_height_deg{0.35};   // 宽搜字号带（deg）
        double glyph_search_max_height_deg{2.60};
        double glyph_min_aspect{0.12};        // 印刷号宽/高带
        double glyph_max_aspect{0.90};
        double glyph_min_area_deg2{0.008};    // 印刷号面积下限（deg^2）
        double merge_gap_deg{0.60};           // 多位数合并：水平间隙（deg）
        double merge_dy_deg{0.15};            // 多位数合并：底边差（deg）
        double merge_dh_ratio{0.10};          // 多位数合并：字高差比例
        int max_digits{4};                    // 印刷号最多位数
        double digit_accept{0.75};            // 模板分下限（0..1）
        double digit_margin{0.05};            // 第一名与第二名分差下限（0..1）
        double first_cell_inset_deg{0.50};    // 首格左界内缩（deg）
        double video_band_min_deg{0.30};      // V 视频尺度：位置带下界（deg）
        double video_glyph_min_height_deg{0.95};    // V 视频尺度：字高带（deg）
        double video_glyph_max_height_deg{1.45};
        double video_digit_accept{0.62};      // V 视频尺度：模板分下限
        double video_merge_gap_deg{0.80};     // V 视频尺度：多位数合并间隙（deg）
        double video_merge_dy_deg{0.25};
        double video_merge_dh_ratio{0.25};
        double video_anchor_tol_deg{0.65};    // V 视频尺度：锚定容差（deg）
        bool operator==(const Printed&) const = default;
    } printed;

    // printed_chain.cpp：多小节休止计数大字（含 V 视频尺度一套）。
    struct Count {
        double band_up_deg{3.30};             // 计数带：谱线上线以上（deg）
        double band_bottom_deg{0.05};         // 计数带下界（deg）
        double digit_min_height_deg{1.40};    // 计数字形高度带（deg）
        double digit_max_height_deg{3.20};
        double digit_min_aspect{0.35};        // 计数字形宽/高带
        double digit_max_aspect{1.05};
        double digit_accept{0.45};            // 模板分下限（0..1）
        double hole_centroid_tol{0.18};       // 最大内孔纵向重心容差（0..1）
        int bottom_clear_px{2};               // 字形底边离搜索带底边的最小距离（px）
        double merge_gap_deg{0.60};           // 两位数计数的合并间隙（deg）
        double merge_dy_deg{0.15};
        double merge_dh_ratio{0.10};
        int max_digits{2};                    // 计数最多位数
        double bar_min_coverage{0.50};        // 多小节休止粗条：行覆盖率下限（0..1）
        double bar_min_run_ratio{0.50};       // 粗条：行内最长连续墨迹/格宽下限（0..1）
        double bar_min_thickness_deg{0.20};   // 粗条：厚度下限（deg）
        int bar_row_pad_px{2};                // 谱线行 ±px 不计入粗条（px）
        int line_row_pad_px{1};               // 擦谱线行时上下各扩的像素（px）
        double video_cut_ratio{0.70};         // V：计数分段阈值 = cut * 该比例（0..1）
        double video_merge_gap_deg{0.80};     // V：两位数计数合并间隙（deg）
        double video_merge_dy_deg{0.25};
        double video_merge_dh_ratio{0.25};
        double video_bar_min_coverage{0.40};  // V：粗条三闸放宽
        double video_bar_min_run_ratio{0.40};
        double video_bar_min_thickness_deg{0.15};
        bool operator==(const Count&) const = default;
    } count;
    bool operator==(const SkeletonThresholds&) const = default;
};

struct SkeletonOptions {
    bool enable_ai_review{false};   // M2 恒 false；AI 审核不在 skeleton 内执行
    bool video_scale{false};        // V 类视频截图尺度（deg 更小、字形相对更大）；CLI 按 class 设置
    int max_pages{64};
    int max_measures{4096};
    SkeletonThresholds thresholds;
};

// 从合并后的 config JSON 读取本层参数（[skeleton] 段；缺键/坏类型回退默认值；未知键忽略）。
// 与 configs/skeleton.toml 的键一一对应，语义见 docs/spec/skeleton_spec.md §4。
Result<SkeletonOptions> load_options(const common::Json& config);

// 输入由调用方持有，输出按值返回；同一输入重复运行结果确定。
Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options);

// 测试/人工审核导出：skeleton.json + measure_XXX.crop.png；不输出整页 before/after。
common::Json to_json(const SkeletonResult& result);
void dump(const SkeletonResult& result, const common::DumpOptions& options);

// 人工审核导出（S7）：page_XXX.systems.png / page_XXX.measures.png / systems_contact.png /
// measures_contact.png / annotations.skeleton.json；平铺写进 options.dir，不建 stage 子目录。
void review_dump(const purify::PurifiedSet& set, const SkeletonResult& result,
                 const common::DumpOptions& options);

}  // namespace aiaomr::skeleton
