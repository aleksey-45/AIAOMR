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
using common::row_kind_name;

enum class Clef { kBass, kTreble, kUnknown };

// 单个小节（系统）的垂直结构行类型，自上而下；TAB 的弦数是 tab 行内部属性。
// 与 recognition/purify 共用 common 的定义，避免两侧枚举漂移。
using common::RowKind;

// 系统内的一行：五线谱行 / TAB 行 / 简谱行；lines 是页面坐标，自上而下。
struct SystemRow {
    RowKind kind{RowKind::kStaff};
    std::vector<float> lines;
    // header 检测结果：多行系统里每行各自一套（行间不要求对齐）；非 staff 行保持默认。
    // 这些字段是"检测 + dump/review 视图"：跨小节/跨系统的语义（生效谱号/调号/拍号）
    // 以 ScoreMeta 的 clef/key/time_signatures 为准，下游不得回查本副本做识别计算。
    Clef clef{Clef::kUnknown};
    bool clef_explicit{false};
    int key_fifths{0};
    bool key_explicit{false};
    int beats{0};
    int beat_type{0};
    bool time_explicit{false};
    int clef_key_right{0};
    int time_right{0};
    int header_right{0};
};

struct TimeSignature {
    int measure{0};   // 显示格/小节号，1 起
    int beats{0};
    int beat_type{0};
};

// 拍号事件：系统 header（换行重印）或系统内小节线后的中途变更。
enum class TimeSigSource { kHeader, kChange, kCourtesy, kInherit };

struct TimeSigEvent {
    int measure{0};                    // 显示格/小节号，1 起
    int page{0};                       // 1 起
    int system{0};                     // 1 起
    int row_index{0};                  // SystemLayout.rows 下标（staff 行）
    common::Rect box;                  // 页面坐标
    int beats{0};
    int beat_type{0};
    TimeSigSource source{TimeSigSource::kChange};
    double confidence{0.0};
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

// 签名字形类别：谱号 / 调号 / 拍号。系统 header 与系统内换拍/换调/换谱号都记成同一类。
enum class SignatureKind { kClef, kKey, kTime };

// 单处签名字形（页面坐标）：系统 header 或某小节左缘重印的调/谱/拍号。
// 只作同层裁切与 review 的位置依据；生效值以 ScoreMeta.clef/key/time_signatures 为准。
struct SignatureGlyph {
    int measure{0};      // 显示格号，1 起
    int page{0};         // 1 起
    int system{0};       // 1 起
    int row_index{0};    // SystemLayout.rows 下标（staff 行）
    SignatureKind kind{SignatureKind::kClef};
    common::Rect box;    // 页面坐标
    Clef clef{Clef::kUnknown};   // kind==kClef 时有效
    int fifths{0};                // kind==kKey 时有效（0=不可读）
    int beats{0};                 // kind==kTime 时有效
    int beat_type{0};             // kind==kTime 时有效
    double confidence{0.0};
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
    std::vector<SystemRow> rows;      // 系统垂直结构，自上而下；行线位在 rows[].lines
    // P3：从 purify systems[] 消费时的证据（旧路径保持 false/默认；skeleton.json 仅在
    // 本次 build 有 from_purify 时输出这四个字段，见 API 文档）。
    bool from_purify{false};                 // true=band/deg/rows 来自 purify::ScoreSystem
    bool deg_estimated{false};               // true=purify 由 TAB 弦距换算（无五线行）
    std::vector<purify::MergePart> merged_from;   // 跨帧合并来源（P2.5）；空=单帧
    double merge_confidence{1.0};            // 0..1；单帧恒为 1.0
};

struct ScoreMeta {
    int string_count{0};
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<ClefChange> clef_changes;
    std::vector<TimeSignature> time_signatures;   // 初始 + 换拍
    std::vector<TimeSigEvent> time_sig_events;    // 事件明细（dump/review；变更点见 time_signatures）
    // 所有签名字形的位置（header + 系统内换调/换谱号/换拍号）：dump/review 视图；
    // 系统内字形已从小节裁片左缘裁掉，不进入 measure 层。
    std::vector<SignatureGlyph> signature_glyphs;
    std::vector<KeySignature> key_changes;
    std::vector<BarlineMark> barlines;
    std::vector<RepeatMark> repeat_counts;
    std::vector<EndingMark> endings;
    std::vector<NavigationMark> navigations;
    std::vector<MultiRestMark> multi_rests;
    std::vector<SystemLayout> systems;
};

// 小节内的一行裁片：kind 决定下游读法；lines 相对 row image 左上角，自上而下。
struct MeasureRow {
    RowKind kind{RowKind::kStaff};
    common::Rect box;            // 页面坐标
    common::Rect local_box;      // 相对 measure.image 左上角（measure 层多行合并只用这个）
    common::Image image;         // 行裁片
    std::vector<float> lines;    // 相对 image 左上角
};

// 小节裁片。字段分两类：
//   - measure 层输入契约（创建后只读）：image/staff_image/tab_image/staff_lines/tab_lines/
//     deg/index/tab_box/glyph_exclusions；measure 层只消费这些，不回查页面/全局结构；
//   - dump/review 视图：box/page/system/printed/multi_rest_count/header_clipped/time_*，
//     只用于导出与人工审核，不许下游据此做识别计算。
struct MeasureCrop {
    int index{0};             // 显示格序号，1 起、跨页连续
    int printed{0};           // 印刷小节号；0=不可读/无
    int page{0};
    int system{0};            // ScoreMeta.systems 的 index
    common::Rect box;         // 页面坐标的网格框
    common::Image image;      // 完整系统带（兼容 review/dump；业务层优先用下面的分谱图）
    common::Image staff_image;  // 首个五线谱行裁片（measure 输入）
    common::Image tab_image;    // 首个 TAB 行裁片（measure 输入）
    // M-79：滑线检测用的左右邻域像素（各 0.5×TAB spacing，页面坐标裁自邻格）。
    // 只用于 detect_tab_slides 找跨 cell 边界斜线；不参与任何输出坐标/裁片。
    common::Image slide_margin_left;
    common::Image slide_margin_right;
    common::Rect tab_box;       // tab_image 的页面坐标（review 标注用）
    // 子图相对 MeasureCrop.image 左上角的局部框；keep_crop_sub_images=false 时 measure 用它现裁。
    common::Rect staff_local_box;
    common::Rect tab_local_box;
    float deg{0.0f};
    std::vector<float> staff_lines;  // 相对 staff_image 左上角的 y（read_rests 用）
    std::vector<float> tab_lines;    // 相对 tab_image 左上角（或 image 左上角）的 y（read_measure 用）
    std::vector<MeasureRow> rows;    // 小节垂直结构，自上而下（staff 可多行）
    int multi_rest_count{1};  // >1：该显示格代表 N 个实际小节；M4 展开
    bool header_clipped{false};
    // 系统内已识别、但不在 header 里的字形排除区（如中途变更的拍号），相对 image 左上角；
    // measure 层检测（符头/符干/休止）直接跳过这些像素。
    std::vector<common::Rect> glyph_exclusions;
    // 生效拍号（skeleton 内传播后；beats=0 表示仍未知）
    int time_beats{0};
    int time_beat_type{0};
    TimeSigSource time_source{TimeSigSource::kInherit};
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
        int left_run_min_px{24};              // 系统左边线：谱线行上连续暗 run 的最小长度（px）；
                                              // 页面边框/短装饰（1–2px）不算，跳过它们找真正的谱线起点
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
        double change_digit_accept{0.80};     // 系统内拍号变更事件：数字模板分下限（0..1）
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
        double video_glyph_min_height_deg{0.80};    // V 视频尺度：字高带（deg）
        double video_glyph_max_height_deg{1.70};
        double video_digit_accept{0.55};      // V 视频尺度：模板分下限
        double video_merge_gap_deg{0.80};     // V 视频尺度：多位数合并间隙（deg）
        double video_merge_dy_deg{0.25};
        double video_merge_dh_ratio{0.25};
        double video_anchor_tol_deg{0.65};    // V 视频尺度：锚定容差（deg）
        // V 浅灰/粘连号补救（默认开启；非 V 路径不读这些字段，P/S 行为不变）。
        // 视频里的号可能是浅灰（笔画灰度约 185–215）且两位数字在横杠处粘连：页级 cut
        // 会让字形断裂、或把两字并成一个宽连通域后被长宽比门槛整块拒收。这里只放宽
        // 灰度阈值/按列墨谷拆粘连，几何与模板门槛仍逐字生效。
        bool video_relaxed_number_cut{true};     // 号行搜索带改用局部灰度阈值
        double video_local_cut_offset{25.0};     // 局部阈值 = 带均值 − offset（灰度级 0–255）
        double video_local_cut_max_raise{25.0};  // 相对页级 cut 的最大抬高（灰度级）
        double video_local_cut_min{80.0};        // 局部阈值下限（灰度级）
        double video_local_cut_max{235.0};       // 局部阈值上限（灰度级）
        bool video_split_merged_digits{true};    // 粘连数字按列墨谷拆字
        double video_merged_digit_min_aspect{1.05};    // 宽/高超过它才尝试拆
        double video_merged_digit_max_aspect{2.20};    // 超过它不拆（不是两位数）
        double video_merged_digit_window_min_ratio{0.30};  // 拆字谷搜索窗：块宽比例下界
        double video_merged_digit_window_max_ratio{0.72};  // 拆字谷搜索窗：块宽比例上界
        double video_merged_digit_valley_ratio{0.50};  // 谷列墨数 ≤ 比例×中位列墨数才拆
        int video_merged_digit_max_digits{4};    // 拆字最多位数
        double video_recovered_digit_margin{0.04};     // 新增 token 首名−次名分差下限
        double video_recovered_center_gap_deg{0.80};   // 与页级 token 中心距下限（deg）
        // V 行排序 key 合理性：行首 printed 直接当排序 key，单个误读会把整行排到最后。
        // 号值离全体已知号中位数太远 → 判误读、丢弃 key（回退插值）；排序后相邻已知号
        // 跳变过大 → 只记 warning（行序本来不可知，硬丢合法大号会排错段落）。
        double sort_key_median_ratio{4.0};       // key > 已知 key 中位数 × 该倍数 → 丢弃
        double sort_key_chain_jump_ratio{6.0};   // 相邻已知 key 跳变 > 中位跳变 × 该倍数 → warning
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
        double bar_min_thickness_deg{0.20};   // 粗条：厚度下限（deg）；须明显厚于谱线光栅
        double bar_max_glyph_ratio{0.02};     // 粗条列跨度内除谱线/粗条外的墨占比上限（音符/符干/beam）
        int bar_row_pad_px{2};                // 谱线行 ±px 不计入粗条（px）
        int line_row_pad_px{1};               // 擦谱线行时上下各扩的像素（px）
        double video_cut_ratio{0.70};         // V：计数分段阈值 = cut * 该比例（0..1）
        double video_merge_gap_deg{0.80};     // V：两位数计数合并间隙（deg）
        double video_merge_dy_deg{0.25};
        double video_merge_dh_ratio{0.25};
        double video_bar_min_coverage{0.40};  // V：粗条三闸放宽
        double video_bar_min_run_ratio{0.30};
        double video_bar_min_thickness_deg{0.35};
        bool operator==(const Count&) const = default;
    } count;
    bool operator==(const SkeletonThresholds&) const = default;
};

struct SkeletonOptions {
    bool video_scale{false};        // V 类视频截图尺度（deg 更小、字形相对更大）；CLI 按 class 设置
    int max_pages{64};
    int max_measures{4096};
    // 系统排序策略（M7，运行期选项，不对应 config 键）：false=按输入页序处理（每页内保持
    // 检测顺序；有序页输入默认）；true=旧滚动视频 legacy：跨页收集后按行首印刷号全局排序。
    bool system_sort_printed{false};
    // 已知小节垂直结构（来自 recognition rows / --rows）；空=按现有 staff+TAB 配对。
    std::vector<RowKind> layout_rows;
    // 运行期选项，不对应 configs/skeleton.toml 的键（不计入 141 键），由调用方按需设置：
    // CLI 在 --dump/--review 时设 true（导出/画图需要子图），普通运行设 false。
    // 是否在裁片里预存 staff_image/tab_image/rows[].image 子图；默认 true（历史行为）。
    // false 时只留整格 image + staff_local_box/tab_local_box/rows[].local_box，下游按局部框现裁，
    // 省掉每格一份子图拷贝。
    bool keep_crop_sub_images{true};
    // P3：优先消费 purify 的 systems[]（契约见 purify_system_contract_spec §6）。
    // true 且页面有 systems 时跳过 skeleton 自己的整页行检测/系统配对；false 强制旧路径
    // （P5 删除旧检测前的兜底开关）。
    bool systems_from_purify{true};
    // 消费 purify systems 时在 band 内 ±2 px 精修 rows[].lines（不改 band/index/deg），
    // 防重排/缩放带来的线位漂移；精修失败保留 purify 线位并记 warning。
    bool polish_system_lines{true};
    SkeletonThresholds thresholds;
    bool operator==(const SkeletonOptions&) const = default;
};

// 从合并后的 config JSON 读取本层参数（[skeleton] 段及其嵌套子段 [skeleton.<module>]）。
// 嵌套段优先，旧扁平 [skeleton] 同名键作 fallback；缺键/坏类型回退默认值，未知键忽略。
// 与 configs/skeleton.toml 的键一一对应，语义见 docs/spec/skeleton_spec.md §4。
Result<SkeletonOptions> load_options(const common::Json& config);

// 输入由调用方持有，输出按值返回；同一输入重复运行结果确定。
Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options);

// 测试/人工审核导出：skeleton.json + measure_XXX.crop.png；不输出整页 before/after。
common::Json to_json(const SkeletonResult& result);
void dump(const SkeletonResult& result, const common::DumpOptions& options);

}  // namespace aiaomr::skeleton
