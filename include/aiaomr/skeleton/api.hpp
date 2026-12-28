#pragma once

// skeleton 层公共 API（M2）：读全局结构、切系统/小节、产出可交付给 measure 的小节裁片。
// 本层只读件裁图与结构信息，不读音符；判不准返回 warning/空值，不猜。

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::skeleton {

using common::Result;
using common::row_kind_name;

// 谱号：低音谱号（F 谱号）已生产；高音（G 谱号）由 T20 接入检测/读取，枚举先供逐行元数据使用。
// 不支持的谱号按 kUnknown 处理（不猜）。
enum class Clef { kBass, kTreble, kUnknown };

// 单个小节（系统）的垂直结构行类型，自上而下；TAB 的弦数是 tab 行内部属性。
// 与 recognition/purify 共用 common 的定义，避免两侧枚举漂移。
using common::RowKind;

// 系统内的一行：五线谱行 / TAB 行 / 简谱行；lines 是页面坐标，自上而下。
struct SystemRow {
    RowKind kind{RowKind::kStaff};
    std::vector<float> lines;
    // T15 轨道/目标元数据（有效 RowPlan + 目标选择解析；legacy rows 同样填目标轨）：
    common::TrackId track; // 有效 track id；staff/TAB 行非空
    int staff{0};          // 该 track 内 staff 下标（0 起自上而下；TAB 复用目标 staff）
    common::Instrument instrument{common::Instrument::kUnknown}; // 有效 instrument
    std::optional<int> transpose_semitones; // 有效写谱→实音移调（target bass = -12）
    bool target{false};                     // 本系统目标行（每系统恰一个 kept staff；TAB=false）
    // T23：跨小节/跨系统的生效写谱谱号/调号（build 末尾由逐行 header 证据 + 变化字形传播
    // 回填；本系统首小节口径）。`clef_explicit`/`key_explicit` = 生效值已知（true 含继承/
    // 首值；key_explicit=false 表示 unknown，忽略 key_fifths，绝不当 0）；key 0 是合法 C/Am。
    // 原始 header 检测证据留在 skeleton/meta 内部 RowHeader，不对外。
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
    int measure{0}; // 显示格/小节号，1 起
    int beats{0};
    int beat_type{0};
};

// 拍号事件：系统 header（换行重印）或系统内小节线后的中途变更。
enum class TimeSigSource { kHeader, kChange, kCourtesy, kInherit };

struct TimeSigEvent {
    int measure{0};   // 显示格/小节号，1 起
    int page{0};      // 1 起
    int system{0};    // 1 起
    int row_index{0}; // SystemLayout.rows 下标（staff 行）
    common::Rect box; // 页面坐标
    int beats{0};
    int beat_type{0};
    TimeSigSource source{TimeSigSource::kChange};
    double confidence{0.0};
};

struct KeySignature {
    int measure{0};
    int fifths{0}; // -7..7
    // skeleton 只从调号升降号个数读 fifths；关系大小调无法由调号区分且本层无音符证据，
    // 不猜大小调：major 恒为默认 true（已知 limitation，当前无 false 生产者）。
    bool major{true};
};

struct ClefChange {
    int measure{0};
    Clef clef{Clef::kUnknown};
};

// T23：逐 track/逐 staff 有效写谱 meta（meta.tracks；track 为显式 TrackId，staff 轨内 0 起）。
// 初始 clef/key = 该 staff 首个已知生效值（不算 change）；changes 为纯变化、显示格 index、
// 只记真实变化（courtesy/未知/与生效值相同不记）；key 为空 = unknown（≠0；0 合法）。
struct StaffMeta {
    int staff{0};
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<ClefChange> clef_changes;
    std::vector<KeySignature> key_changes;
};

struct TrackMeta {
    common::TrackId track;
    std::vector<StaffMeta> staves; // staff 0 起，按首次出现自上而下
};

// 签名字形类别：谱号 / 调号 / 拍号。系统 header 与系统内换拍/换调/换谱号都记成同一类。
enum class SignatureKind { kClef, kKey, kTime };

// 单处签名字形（页面坐标）：系统 header 或某小节左缘重印的调/谱/拍号。
// 只作同层裁切与 review 的位置依据；生效值以 ScoreMeta.clef/key/time_signatures 为准。
struct SignatureGlyph {
    int measure{0};   // 显示格号，1 起
    int page{0};      // 1 起
    int system{0};    // 1 起
    int row_index{0}; // SystemLayout.rows 下标（staff 行）
    SignatureKind kind{SignatureKind::kClef};
    common::Rect box;          // 页面坐标
    Clef clef{Clef::kUnknown}; // kind==kClef 时有效
    int fifths{0};             // kind==kKey 时有效（0=不可读）
    int beats{0};              // kind==kTime 时有效
    int beat_type{0};          // kind==kTime 时有效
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
    int count{1}; // 该格代表的小节数
};

struct SystemLayout {
    int index{0};                // 全曲 1 起
    int page{0};                 // PurifiedSet page index（0 起）
    common::Rect band;           // 页面坐标：系统上下界
    float deg{0.0f};             // 谱线间距（页面像素）
    std::vector<SystemRow> rows; // 系统垂直结构，自上而下；行线位在 rows[].lines
    // P3：从 purify systems[] 消费时的证据（V 行兜底补回的行保持 false/默认；
    // skeleton.json 仅在本次 build 有 from_purify 时输出这四个字段，见 API 文档）。
    bool from_purify{false};                    // true=band/deg/rows 来自 purify::ScoreSystem
    bool deg_estimated{false};                  // true=purify 由 TAB 弦距换算（无五线行）
    std::vector<purify::MergePart> merged_from; // 跨帧合并来源（P2.5）；空=单帧
    double merge_confidence{1.0};               // 0..1；单帧恒为 1.0
};

struct ScoreMeta {
    int string_count{0};
    std::optional<common::TrackId> target_track; // T15：全曲目标轨 id（各系统目标行一致）
    std::optional<int> target_staff;             // T15：目标行在目标 track 内的 staff 下标
    // T23：逐轨/逐 staff 有效 meta（T03/T30 对齐口径）；time_signatures 仍是曲级 shared。
    // 仍保留下面的全局 clef/key/changes 字段给 legacy 目标路径与旧消费者兼容。
    std::vector<TrackMeta> tracks;
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<ClefChange> clef_changes;
    std::vector<TimeSignature> time_signatures; // 初始 + 换拍
    std::vector<TimeSigEvent> time_sig_events;  // 事件明细（dump/review；变更点见 time_signatures）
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
    common::Rect box;         // 页面坐标
    common::Rect local_box;   // 相对 measure.image 左上角（measure 层多行合并只用这个）
    std::vector<float> lines; // 相对行裁片左上角（像素见 MeasureCropImages.rows）
    // T15：逐行轨道/目标；legacy pair 路径 rows 为空。
    common::TrackId track;
    int staff{0};
    common::Instrument instrument{common::Instrument::kUnknown};
    std::optional<int> transpose_semitones;
    bool target{false};
    int row_index{-1}; // SystemLayout.rows 下标
    // T23：本显示格（物理小节）的生效写谱谱号/调号（初始+变化传播后；T17 透传到
    // StaffRowSymbols）。`clef_explicit`/`key_explicit` = 已知（key 含继承/首值；false =
    // unknown，忽略 key_fifths；0 是合法 C/Am）。下游不得回查全局 meta.clef/key 代替。
    Clef clef{Clef::kUnknown};
    bool clef_explicit{false};
    int key_fifths{0};
    bool key_explicit{false};
};

// 小节裁片（几何/数据；像素在窗口的 MeasureCropImages 里，不进整曲结果）。
// 字段分三类：
//   - measure 识别输入（创建后只读）：rows/staff_local_box/tab_local_box/staff_lines/
//     tab_lines/deg/index/glyph_exclusions；像素经 MeasureCropImages 与之一一对应，
//     measure 层只消费这些，不回查页面/全局结构；
//   - 坐标/调度契约（A4）：box = 裁片框（页面坐标，= image 左上角，不是切分网格框）；
//     page/system 供 skeleton 相邻对 helper 使用；multi_rest_count、time_* 是显式传入 measure
//     的真实输入（A2 起经 MeasureCellInput），经 MeasureInput 投影，不再只是视图字段；
//   - dump/review 视图：printed/header_clipped/tab_box 只用于导出与人工审核，不许下游据此
//     做识别计算。
struct MeasureCrop {
    int index{0};   // 显示格序号，1 起、跨页连续
    int printed{0}; // 印刷小节号；0=不可读/无
    int page{0};
    int system{0};        // ScoreMeta.systems 的 index
    common::Rect box;     // 裁片框（页面坐标；= image 左上角）
    common::Rect tab_box; // tab_image 的页面坐标（review 标注用）
    // 子图相对 MeasureCrop.image 左上角的局部框；keep_crop_sub_images=false 时 measure 用它现裁。
    common::Rect staff_local_box;
    common::Rect tab_local_box;
    float deg{0.0f};
    std::vector<float> staff_lines; // 相对 staff_image 左上角的 y（read_rests 用）
    std::vector<float> tab_lines; // 相对 tab_image 左上角（或 image 左上角）的 y（read_measure 用）
    std::vector<MeasureRow> rows; // 小节垂直结构，自上而下（staff 可多行）
    int multi_rest_count{1};      // >1：该显示格代表 N 个实际小节；M4 展开
    bool header_clipped{false};
    // 系统内已识别、但不在 header 里的字形排除区（如中途变更的拍号），相对 image 左上角；
    // measure 层检测（符头/符干/休止）直接跳过这些像素。
    std::vector<common::Rect> glyph_exclusions;
    // 生效拍号（skeleton 内传播后；beats=0 表示仍未知）
    int time_beats{0};
    int time_beat_type{0};
    TimeSigSource time_source{TimeSigSource::kInherit};
};

// 一个窗口内单个小节的像素帧（与 MeasureCrop 一一对应；窗口结束即可释放）。
struct MeasureCropImages {
    common::Image image;       // 整格裁片（crop_image(page, box)）
    common::Image staff_image; // 首个五线谱行裁片（measure 输入）
    common::Image tab_image;   // 首个 TAB 行裁片（measure 输入）
    // M-79：滑线检测用的左右邻域像素（各 0.5×TAB spacing，页面坐标裁自邻格）。
    // 只用于 detect_tab_slides 找跨 cell 边界斜线；不参与任何输出坐标/裁片。
    common::Image slide_margin_left;
    common::Image slide_margin_right;
    std::vector<common::Image> rows; // 与 MeasureCrop.rows 同下标；行裁片
};

// 一次页窗口的 measure 输入：全局 index 的数据 + 仅本窗口有效的像素。
// images 与 measures 同长；由 SkeletonSession::take_window 产出，CLI 按窗口消费后释放。
struct MeasureCropWindow {
    std::vector<MeasureCrop> measures;
    std::vector<MeasureCropImages> images;
};

// A4：measure 层显式输入投影。只含 measure/writers 可消费的契约字段，不含
// page/system/printed/header_clipped/tab_box 等页面/全局视图；不改 MeasureCrop 字段/JSON。
struct MeasureInput {
    int index{0};
    common::Rect box;    // 裁片框（页面坐标；= image 左上角）
    common::Image image; // 整格裁片
    common::Image staff_image;
    common::Image tab_image;
    common::Image slide_margin_left;
    common::Image slide_margin_right;
    common::Rect staff_local_box;
    common::Rect tab_local_box;
    float deg{0.0f};
    std::vector<float> staff_lines;
    std::vector<float> tab_lines;
    std::vector<MeasureRow> rows;
    std::vector<common::Image> row_images; // 与 rows 同下标；行图（空=按 row.local_box 现裁）
    std::vector<common::Rect> glyph_exclusions;
    int time_beats{0};
    int time_beat_type{0};
    TimeSigSource time_source{TimeSigSource::kInherit};
    int multi_rest_count{1};
};

// A4：显式投影（只复制输入契约字段 + 本窗口像素；不修改 crop，不读/不暴露页面视图字段）。
MeasureInput measure_crop_input(const MeasureCrop& crop, const MeasureCropImages& images);

// A4：相邻对几何投影——同一系统内左右相邻判定只读这里的几何，measure 不再直接读
// page/system/box。same_system=同 page 且同 system；gap_px=right.box.x-left.box.x1()
// （负=重叠）；overlap_px=两格 box 纵向重叠高度（可为负）；min_height_px=两格高度较小者。
struct MeasureNeighbor {
    bool same_system{false};
    int gap_px{0};
    int overlap_px{0};
    int min_height_px{0};
};
MeasureNeighbor measure_neighbor(const MeasureCrop& left, const MeasureCrop& right);

// A4：页面 x 重建单源（writers 事件定位与 review 标注共用；口径见 measure_spec §1）：
// - staff 符号帧：多 staff 行时 measure 已把行偏移换算回 crop.image 帧；单行相对 staff
//   子图（原点 = staff_local_box；缺框 = crop.image）；行可读 = kind=staff、lines>=2 且
//   local_box 或 image 非空（keep_crop_sub_images=false 时 row.image 为空）。
// - tab 读取帧：x_ratio 按 TAB 读取宽归一（tab_image 宽 → tab_local_box 宽 → crop.image 宽）。
struct StaffFrame {
    int x{0}; // 相对 MeasureCrop.box 左上角的页面偏移
    int y{0};
};
StaffFrame staff_frame_offset(const MeasureCrop& crop);
double staff_page_x(const MeasureCrop& crop, double local_x);
common::Rect tab_page_frame(const MeasureCrop& crop);
double tab_page_x(const MeasureCrop& crop, double x_ratio);

using SkeletonWarning = common::Warning;

struct SkeletonResult {
    ScoreMeta meta;
    std::vector<MeasureCrop> measures;
    std::vector<SkeletonWarning> warnings;
};

// 五线谱固定为 5 条谱线；这不是用户可调参数。TAB 行数才由输入决定。
inline constexpr int kStaffLineCount = 5;

// skeleton 层可调阈值。默认值 = M2 各模块层内常量（S9 前），因此默认配置下行为不变；
// configs/skeleton.toml 的每个键在 load_options 里映射到本结构的一个字段。
// 单位约定：deg = 谱线间距（五线间距）像素；px = 页面/裁片像素；ratio/aspect 无量纲。
struct SkeletonThresholds {
    // split 与 marks 共用的反复圆点判据（同一语义，两处同值；拆分会导致行为漂移）。
    struct Common {
        double repeat_dot_max_deg{0.8};         // 圆点外接框长边上限（deg）
        double repeat_dot_min_area_deg2{0.015}; // 圆点连通域面积下限（deg^2；0.015deg²≈6px²@20deg）
        double repeat_dot_reach_deg{1.2};       // 圆点相对小节线簇的搜索半径（deg）
        double repeat_dot_row_tol_deg{0.4};     // 圆点中心到 1.5/2.5deg 行的容差（deg）
        double merge_gap_deg{0.60};             // 多位数合并：水平间隙（deg）
        double merge_dy_deg{0.15};              // 多位数合并：底边差（deg）
        double merge_dh_ratio{0.10};            // 多位数合并：字高差比例
        bool operator==(const Common&) const = default;
    } common;

    // lines.cpp：五线组 + TAB 组配对。
    struct Lines {
        double line_spacing_tol{0.25}; // 等间距容差（相对中位间距）
        double tab_spacing_ratio{1.2}; // TAB 弦间距 / 五线间距 下限
        double tab_gap_min_deg{2.0};   // 五线末线到 TAB 首线的间距下限（deg）
        double tab_gap_max_deg{20.0};  // 同上上限（deg）
        bool operator==(const Lines&) const = default;
    } lines;

    // measure_split.cpp：系统内小节切分。
    struct Split {
        double staff_bar_coverage{0.90};    // 五线带竖线贯穿率下限（0..1）
        double tab_bar_coverage{0.75};      // TAB 带竖线贯穿率下限（0..1）
        double bar_cluster_gap_deg{1.5};    // 同一小节线的多根竖线合并间距（deg）
        double min_measure_width_deg{0.15}; // 最小小节框宽（deg；0.15deg≈3px@20deg）
        double interior_margin_deg{0.25};   // 剔除系统首尾竖线的内缩量（deg）
        double tab_band_trusted_deg{2.5};   // TAB 带可信的最小高度（deg）
        double edge_gap_deg{5.0};           // 所选带终点距右缘超过该值时补线（deg）
        double edge_take_deg{3.5};          // 补线：另一带贴右缘的容差（deg）
        double edge_clear_deg{2.0};         // 补线：与已选末条线的净距（deg）
        bool operator==(const Split&) const = default;
    } split;

    // api.cpp：裁片。
    struct Crop {
        double crop_margin_deg{0.5};          // 裁片纵向（上下）外扩，单位 deg；横向不外扩
        double boundary_trim_search_deg{1.6}; // 左右边界装饰（小节线/反复圆点）搜索窗，单位 deg
        bool operator==(const Crop&) const = default;
    } crop;

    // meta.cpp：系统 header（谱号/调号/拍号与 header 右缘）。
    struct Header {
        double region_ratio{0.45}; // header 搜索窗宽上限占页剩余宽度比例（0..1）
        double left_run_min_deg{
            1.2};                 // 系统左边线：谱线行连续暗 run 最小长度（deg；1.2deg≈24px@20deg）
                                  // 页面边框/短装饰不算，跳过它们找真正的谱线起点
        double band_pad_deg{0.7}; // 谱带上下各留的 pad（deg）
        double window_deg{10.5};  // header 字形搜索窗宽（deg）
        double start_gap_deg{2.0};        // 首个字形离系统左边线的最大间隙（deg）
        double join_gap_deg{1.1};         // header 字形串内部水平间隙上限（deg）
        double end_pad_deg{0.4};          // 串右缘外扩 pad（deg）
        double block_min_area_deg2{0.02}; // header 墨块面积下限（deg^2）
        double clef_min_width_deg{1.2};   // 谱号宽/高下限（deg）
        double clef_max_width_deg{3.2};
        double clef_min_height_deg{3.3};
        // 高谱号带 = 中线 ±(clef_max_height_deg/2 + band_pad)，只给 treble 候选搜索；8.0 来自
        // 7.198×1.09≈7.85 圆整，只决定带半高、不是候选高度上限（谱号仅 treble/bass；8.27deg
        // treble-8 也收）。
        double clef_max_height_deg{8.0};
        // 谱号仅 treble/bass 两类，放宽接受门：Hello 真 treble .938-.946；treble-8 .427/.350；
        // 几何合格非谱号候选 .038-.166。0.40/.30 落 .427/.350 与假最大 .166 之间（原 T01
        // .65/.45）。
        double clef_match_accept{0.40};
        double clef_match_min_margin{0.30};
        double clef_dot_max_deg{0.9}; // 谱号圆点外接框上限（deg）
        double clef_dot_min_height_deg{0.20};
        double clef_dot_min_area_deg2{0.015}; // 圆点面积下限（deg^2；0.015deg²≈6px²@20deg）
        double clef_dot_reach_deg{1.5};       // 圆点搜索窗：谱号右缘起（deg）
        double key_run_min_width_deg{0.2};    // 调号字形列段宽（deg）
        double key_run_max_width_deg{2.2};
        double key_min_height_deg{1.8}; // 调号字形高度带（deg）
        double key_max_height_deg{3.0};
        double key_max_accidentals{7.0}; // 调号升降号数量上限
        // T21 调号字形接受门（T01 sharp/flat/natural 原型 + T02 binary F1；1px 容差 + 谱线 mask）：
        // T01 acc 验证集（LOO）mild 正样本 min .874 / margin min .031（closed .932/.061）；clean
        // 75/75、mild 600/600、moderate 748/750、stress ~82/150。0.80 = LOO mild min − .074（给
        // 真实页谱线 mask/低清余量）；0.03 = LOO mild margin min。stress/模糊不过门 → unknown。
        double key_match_accept{0.80};
        double key_match_min_margin{0.03};
        // T21：调号字形宽度下限（deg）。T01 acc 原型宽 natural 0.668 / flat 0.865 / sharp 0.984
        // deg，验证渲染比例 0.70–1.50 → 最小 0.668×0.70=0.468deg；0.45 为其向下取整余量，
        // 排除窄单竖笔（符干 0.21–0.35deg，T02 binary F1 在 4–5px 宽时会把实心竖条当 ♯/♭）；
        // 真实页调号 ♭ 实测 0.92–0.97deg（p12/tenshi/night_dancer）。仅作用于模板门，不缩
        // key 几何候选（key_run_min_width_deg 仍 0.2，供告警/切线）。
        double key_match_min_width_deg{0.45};
        // CP5-B（T21 follow-up）：调号判定改用「标准调号线位 + 紧贴同 y 符头」两道实测门，
        // 取代旧 4deg 宽窗 accidental_has_following_notehead（真调号→首符头实测 2.37–6.27deg，
        // 4deg 窗误伤真调号）。真实页测量见 docs/reports/20261224_key_signature_data.md（CP5-C）：
        // - 线位：真调号 bbox 中心 vs 标准音位偏差 ≤0.13deg；bass ♯中心=音位（F 首位1.0deg），
        //   ♭中心=音位−0.52deg（B♭首位2.48deg），♮中心=音位；假 key 多为非首位（2.0/2.5/3.43）。
        double key_slot_tolerance_deg{0.35};
        // - 紧贴符头：60 个假 key 中 58 个单字形右侧跟 head-like 组件（gap 0.20–0.57deg、
        //   gap/glyph_width 0.20–0.61）；真调号→同 y 符头 gap≥2.37deg。head-like 组件实测：
        //   宽 1.07–1.23、高 0.40–0.90、dy −0.03..+0.50、fill .33–.84（实心 .68–.84/空心
        //   .33–.49）。 0.9deg gap 门在假 max .57 与真 min 2.37
        //   之间；时间数字上半片（宽≥1.7deg）不致误伤。
        double key_head_gap_max_deg{0.9};
        double key_head_min_width_deg{0.75};
        double key_head_max_width_deg{1.40};
        // 宽空心符头（全音符/二分音符）被临时号紧贴时容易比普通符头宽：eternal_flame m10
        // C 大调首音 ♯ 后接空心符头 w1.67×h1.00deg（gap .27deg、dy 0、fill .45），
        // 超出窄 head 上限 1.40；1.67 是 WIP 宽头实测，2.0 留余量。真调号→同 y 符头
        // gap≥2.37，仍被 gap 门排除；拍号下一项由 lookahead 跳过本门。
        double key_head_wide_max_width_deg{2.0};
        // 0.30：落在谱线上的实心符头被擦线切成半片，半片 h≈0.33（go_go m30/m149 的
        // 4♭+首音♮ 后带符尾实心符头下段 w1.0×h0.33 fill.73）；0.40 会漏判。dy 门仍把
        // 上方带符干/符尾的合并块排除，故只认下半片。
        double key_head_min_height_deg{0.30};
        double key_head_max_height_deg{1.10};
        double key_head_min_dy_deg{-0.15};
        double key_head_max_dy_deg{0.60};
        double key_head_min_fill_ratio{0.25};
        // - 粘连调号簇（2♯/5♯ 被排成紧邻列）：parade 2♯ 宽 2.03deg、hanabi 5♯ 宽 5.06deg；
        //   单字形 ≤1.3deg，barline-like 宽 <1.0deg → ≥1.5deg 的 split 宽块按 key 簇处理（也
        //   不再终止 header 链）。簇内 sharp 双竖笔：竖向墨程 2.29–2.65deg vs 横杠 ≤1.82deg →
        //   stem_min_span 1.9deg；双竖笔宽 0.14–0.18deg（stroke 宽带内）；成对中心匹配标准
        //   ♯ 音位（parade 0.97/2.50；hanabi 1.06/2.50/0.50/1.97/3.50）→ 每对 +1♯。
        double key_cluster_min_width_deg{1.5};
        double key_cluster_stem_min_span_deg{1.9};
        // ♯ 簇竖笔最小宽（deg）：真竖笔 0.13–0.21（parade .14 / hanabi .18 / go_go 2♯ ~.13）；
        // parade sys12 两 ♯ 相邻横杠在 x221–222 叠成 2px 宽、span2.9–3.2 的假竖笔 → .068deg；
        // 0.10 排除假竖笔同时保留真竖笔（原 stroke_min_width_deg .06 太宽）。
        double key_cluster_stem_min_width_deg{0.10};
        double barline_like_width_deg{0.5}; // 小节线形字形：宽/高（deg），终止 header 链
        double barline_like_height_deg{4.2};
        double item_staff_tol_deg{0.35};        // header 字形必须落在谱表带内的容差（deg）
        double timesig_run_min_width_deg{0.55}; // 拍号列段宽（deg）
        double timesig_run_max_width_deg{2.0};
        double timesig_min_height_deg{3.2}; // 拍号数字对高度带（deg）
        double timesig_max_height_deg{4.2};
        // CP5-B：系统内拍号事件扫描 band 的上下余量（deg）。m108 的 2/4 字形上缘高过顶线
        // 1.09deg（y4226 vs 顶线4258，deg29，glyph 高 3.93deg），旧 band_pad .7 切掉数字
        // 顶部 12px → 数字读不过/几何失败；事件扫描按拍号字形给足 1.25 顶 / 1.0 底。
        double timesig_event_top_pad_deg{1.25};
        double timesig_event_bottom_pad_deg{1.0};
        // CP5-B：拍号上下半片各自的最小墨宽（deg）。真 4/4/2/4 数字半片墨宽约 0.8–1.1deg；
        // go_go m43 首音（符干+符头列 run）被误读 1/4 时上半片仅符干 ~0.13deg → 拒。0.45
        // 取二者之间。P0 起同一门也约束多位数每个数字 run（旧接受读贡献 run 最窄 1.15deg）：
        // plan_b sys1 真 "1" 右侧 1px 竖线碎片会拆成 11/4，滤掉后读回 1/4。
        double timesig_half_min_width_deg{0.45};
        double change_digit_accept{0.80}; // 系统内拍号变更事件：数字模板分下限（0..1）
        bool operator==(const Header&) const = default;
    } header;

    // marks.cpp：小节线/反复/xN/ending/导航判据。
    struct Marks {
        double bar_coverage{0.85};           // 结构记号小节线贯穿率下限（0..1）
        double bar_column_merge_deg{0.1};    // 小节线列合并间隙（deg；0.1deg≈2px@20deg）
        double repeat_gap_deg{2.0};          // 小节线簇合并间距（deg）
        double boundary_tol_deg{0.8};        // 线簇中心到 box 右缘的容差（deg）
        double thick_line_deg{0.35};         // 粗线（终止线）厚度下限（deg）
        double text_digit_accept{0.75};      // 印刷小号数字模板分下限（0..1）
        double beat_type_digit_accept{0.87}; // 拍号数字 verify 分下限（BLSME 产品空间库，P0 标定）
        double stroke_peak_ratio{0.60};      // 竖笔列投影峰值比例（0..1）
        double stroke_merge_deg{0.1};        // 相邻竖笔列合并间隙（deg；0.1deg≈2px@20deg）
        double stroke_min_width_deg{0.06};   // 竖笔宽度带（deg）
        double stroke_max_width_deg{0.40};
        double stroke_pair_gap_deg{0.9};        // 双笔配对最大间距（deg）
        double stroke_align_tol_deg{0.30};      // 双笔齐平容差（deg）
        double text_band_up_deg{3.4};           // 谱表上方文字带：上界（deg）
        double text_band_gap_deg{0.5};          // 文字带下界距谱线顶（deg）
        double text_glyph_min_height_deg{0.45}; // 文字字形高度带（deg）
        double text_glyph_max_height_deg{1.80};
        double text_glyph_min_aspect{0.10}; // 文字字形宽/高带
        double text_glyph_max_aspect{1.50};
        double text_glyph_min_area_deg2{0.005};    // 文字字形面积下限（deg^2）
        double text_token_gap_deg{0.35};           // 文字 token 内字形间隙（deg）
        double x_times_back_deg{5.0};              // xN 候选区：末格右缘向左（deg）
        double x_times_forward_deg{3.0};           // xN 候选区：末格右缘向右（deg）
        double ending_bracket_min_width_deg{5.0};  // ending 括号宽度下限（deg）
        double ending_bracket_max_height_deg{1.2}; // ending 括号高度上限（deg）
        int ending_bracket_min_thin_ratio{4};      // 括号宽/厚比下限
        double ending_bracket_min_lift_deg{1.2};   // 括号中心离谱线顶下限（deg）
        double ending_hook_min_drop_deg{0.35};     // 端点钩向下最短长度（deg）
        double ending_hook_max_width_deg{0.25};    // 端点钩横向容差（deg）
        double ending_pass_search_deg{2.5};        // pass 数字搜索窗宽（deg）
        int navigation_min_glyphs{3};              // 导航候选最少字形数
        double navigation_min_width_deg{2.5};      // 导航候选最小 token 宽（deg）
        double printed_anchor_exclude_deg{2.0};    // 与格首锚点重合的排除半径（deg）
        bool operator==(const Marks&) const = default;
    } marks;

    // printed_chain.cpp：印刷小节号链（含 V 视频尺度一套）。
    struct Printed {
        double band_min_deg{0.35}; // 号底边到谱线上线的位置带（deg）
        double band_max_deg{3.00};
        double search_min_deg{0.20}; // 宽搜带（记录位置带外原因用）（deg）
        double search_max_deg{3.60};
        double anchor_tol_deg{0.50};       // 号中心到小节线的最大水平距离（deg）
        double glyph_min_height_deg{0.60}; // 印刷号字高带（deg）
        double glyph_max_height_deg{1.00};
        double glyph_search_min_height_deg{0.35}; // 宽搜字号带（deg）
        double glyph_search_max_height_deg{2.60};
        double glyph_min_aspect{0.12}; // 印刷号宽/高带
        double glyph_max_aspect{0.90};
        double glyph_min_area_deg2{0.008}; // 印刷号面积下限（deg^2）
        double digit_accept{0.75};         // 模板分下限（0..1）
        double digit_margin{0.05};         // 第一名与第二名分差下限（0..1）
        double first_cell_inset_deg{0.50}; // 首格左界内缩（deg）
        // V 浅灰/粘连号补救（默认开启；非 V 路径不读这些字段，P/S 行为不变）。
        // 视频里的号可能是浅灰（笔画灰度约 185–215）且两位数字在横杠处粘连：页级 cut
        // 会让字形断裂、或把两字并成一个宽连通域后被长宽比门槛整块拒收。这里只放宽
        // 灰度阈值/按列墨谷拆粘连，几何与模板门槛仍逐字生效。
        // V 行排序 key 合理性：行首 printed 直接当排序 key，单个误读会把整行排到最后。
        // 号值离全体已知号中位数太远 → 判误读、丢弃 key（回退插值）；排序后相邻已知号
        // 跳变过大 → 只记 warning（行序本来不可知，硬丢合法大号会排错段落）。
        double sort_key_median_ratio{4.0};     // key > 已知 key 中位数 × 该倍数 → 丢弃
        double sort_key_chain_jump_ratio{6.0}; // 相邻已知 key 跳变 > 中位跳变 × 该倍数 → warning
        bool operator==(const Printed&) const = default;
    } printed;

    // printed_chain.cpp：多小节休止计数大字（含 V 视频尺度一套）。
    struct Count {
        double band_up_deg{3.30};          // 计数带：谱线上线以上（deg）
        double band_bottom_deg{0.05};      // 计数带下界（deg）
        double digit_min_height_deg{1.40}; // 计数字形高度带（deg）
        double digit_max_height_deg{3.20};
        double digit_min_aspect{0.35}; // 计数字形宽/高带
        double digit_max_aspect{1.05};
        double digit_accept{0.45};      // 模板分下限（0..1）
        double hole_centroid_tol{0.18}; // 最大内孔纵向重心容差（0..1）
        double bottom_clear_deg{0.1};   // 字形底边离搜索带底边的最小距离（deg；0.1deg≈2px@20deg）
        double bar_min_coverage{0.50};  // 多小节休止粗条：行覆盖率下限（0..1）
        double bar_min_run_ratio{0.50}; // 粗条：行内最长连续墨迹/格宽下限（0..1）
        double bar_min_thickness_deg{0.20}; // 粗条：厚度下限（deg）；须明显厚于谱线光栅
        double bar_max_glyph_ratio{0.02}; // 粗条列跨度内除谱线/粗条外的墨占比上限（音符/符干/beam）
        double bar_row_pad_deg{0.1};      // 谱线行 ±pad 不计入粗条（deg；0.1deg≈2px@20deg）
        bool operator==(const Count&) const = default;
    } count;
    bool operator==(const SkeletonThresholds&) const = default;
};

struct SkeletonOptions {
    int max_pages{64};
    int max_measures{4096};
    // 系统排序策略（M7，运行期选项，不对应 config 键）：false=按输入页序处理（每页内保持
    // 检测顺序；有序页输入默认）；true=旧滚动视频 legacy：跨页收集后按行首印刷号全局排序。
    bool system_sort_printed{false};
    // 已知小节垂直结构（来自 recognition rows / --rows）；与 purify systems rows 不一致时
    // 记 layout_conflict 并以 purify 为准（不再用于 skeleton 整页行配对）。
    std::vector<RowKind> layout_rows;
    // 无 TAB 谱面没有 tab_lines 可数弦：用 recognition/--strings 给的弦数，供上层写出使用。
    int string_count_hint{0};
    // 运行期选项，不对应 configs/skeleton.toml 的键（不计入 158 键），由调用方按需设置：
    // CLI 在 --dump/--review 时设 true（导出/画图需要子图），普通运行设 false。
    // 是否在窗口像素帧里预存 staff_image/tab_image/rows[] 子图；默认 true（历史行为）。
    // false 时只留整格 image + staff_local_box/tab_local_box/rows[].local_box，下游按局部框现裁，
    // 省掉每格一份子图拷贝。
    bool keep_crop_sub_images{true};
    // 页窗口大小（运行期选项，不对应 config 键）：1..4；0=整批（回退/整批入口）。
    // CLI --window-pages 默认 2；V 的 system_sort_printed 整批路径忽略本值。
    int window_pages{2};
    // 输入域（purify 判定的类；运行期选项，不对应 config 键）。build_skeleton 从
    // PurifiedSet.report.cls 覆盖；会话调用方（CLI）按净化结果设置。V 行恢复只在 V 域启用。
    purify::PurifyClass input_class{purify::PurifyClass::kP};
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

// 输入由调用方持有，输出按值返回；同一输入重复运行结果确定。T2：PurifiedSet 有 systems
// 时走系统直供路径（不读 PurifiedPage 像素）；无 systems 时退回迁移期页路径（T4/T5 删除）。
Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options);

// 系统级整批入口（T2 主路径）：按系统条（虚拟 page 坐标）处理；不读 PurifiedPage 像素，
// 不调用 recover_uncovered_rows。同页全部系统条重建页级灰度并做页级 flatten（与页路径一致）；
// 输入须按虚拟页升序且每页完整。window_pages=每窗口最多虚拟页数（0=全部；同页不拆窗）。
Result<SkeletonResult> build_skeleton(std::span<const purify::PurifiedSystem> systems,
                                      const SkeletonOptions& options);

// 系统/页窗口会话：skeleton 逐窗口消费输入并只保留本窗口裁片像素，整曲结果只累计数据。
// 生命周期：append_window* -> take_window（每个窗口）-> finish -> result/take_result。
// 输入像素由调用方持有；会话只在 append_window 调用期间借用传入的页图/系统条，返回后
// 不保留任何 frame.image/mask/页面图引用（裁片像素已复制进 take_window 的结果）。
// 同一会话只能使用一种输入（页或系统），混合调用返回 E_SKELETON_FAILED。
class SkeletonSession {
  public:
    explicit SkeletonSession(const SkeletonOptions& options);
    ~SkeletonSession();
    SkeletonSession(SkeletonSession&&) noexcept;
    SkeletonSession& operator=(SkeletonSession&&) noexcept;
    SkeletonSession(const SkeletonSession&) = delete;
    SkeletonSession& operator=(const SkeletonSession&) = delete;

    // 迁移期页入口：处理下一段连续页（pages.front() 的全局页下标 = page_index_offset）；
    // 随后静默刷新跨页派生 meta（拍号/生效谱号调号），供本次 take_window 的 staff/measure
    // 使用。system_sort_printed=true 时必须一次传入全部页（整批排序）。
    common::Result<void> append_window(std::span<const purify::PurifiedPage> pages,
                                       int page_index_offset);
    // 系统级入口（T2 主路径）：处理一段连续系统条（按系统序；虚拟页号取 system.system.page，
    // 无需偏移）。每次 append 必须含每个虚拟页的全部系统条且按页升序（窗口不拆页；不完整/
    // 乱序页返回 E_SKELETON_FAILED）。返回后不保留 frame.image/mask 引用；
    // system_sort_printed=true 时必须一次传入全部系统条（整批排序）。
    common::Result<void> append_window(std::span<const purify::PurifiedSystem> systems);
    // 取走自上次 take 以来追加的窗口：measures 为数据副本（全局 index），images 为移动出的
    // 本窗口像素；两者同长。每窗口调用一次，用完由调用方释放。
    common::Result<MeasureCropWindow> take_window();
    // 收尾：非空校验 + 5 个 finalize pass（warning 只在这一次产出）；之后 result() 有效。
    common::Result<void> finish();
    const SkeletonResult& result() const;
    SkeletonResult take_result();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 测试/人工审核导出：skeleton.json（整曲数据，无像素）；不输出整页 before/after。
common::Json to_json(const SkeletonResult& result);
common::Result<void> dump(const SkeletonResult& result, const common::DumpOptions& options);
// 窗口裁片 PNG：measure_XXX.crop.png +（有图时）staff/tab 子图；写入 dir。
common::Result<void> dump_crops(const MeasureCropWindow& window, const std::filesystem::path& dir);

} // namespace aiaomr::skeleton
