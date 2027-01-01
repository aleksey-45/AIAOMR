#pragma once

// measure 层公共 API：机械读 TAB 谱 + staff/rests 休止符。
//
// 范围：
// - TAB：弦号/品位/连音/闷音/列顺序；不输出时值/Beat/小节自洽。
// - staff/rests：五线谱休止：全/二走线位锚定的小矩形结构门，四/八/十六/三十二走模板匹配；
//   六十四当前只有枚举/名称，无检测产出。
// - 输入契约（A12-2/页窗口）：四个 reader 只收 skeleton::MeasureInput（A4 显式投影；无 page/
//   system/printed/header_clipped/tab_box）；阶段编排 read_measure_cells/read_staff_cells/
//   read_measure_rows 收 skeleton::ScoreMeta + MeasureCropWindow（窗口几何数据 + 仅本窗口
//   像素），在层内投影 MeasureInput/MeasureNeighbor 后再传给 reader；measure 只按白名单读
//   MeasureCrop/MeasureRow 几何字段（不读 page/system/printed 等视图字段）。`read_measure`
//   不读 staff_lines，`read_rests`/staff 子阶段读 staff_lines。
//   旧白名单（crop.* 字段清单）已废除；输入契约以 MeasureInput 字段与下面 reader 签名为准；
//   阶段编排与相邻对只走 MeasureInput/MeasureNeighbor。
// - 输出按"列"组织：TabColumn 是同一 x 位置上的所有 TAB 数字；同列多音 = 和弦。
//   本层不推断列与五线谱事件的对齐，也不推断音符时值。
//
// 归一化口径（与 tab_digits.cpp / common/glyph_match/digit_classifier.cpp 的注释一一对应）：
// - 坐标：所有几何长度阈值以 TAB 弦距 tab_spacing 为单位（相邻 TAB 弦线中位间距，裁片像素），
//   不用 px、也不用五线谱 deg；x_ratio = 列中心 x / TAB 读取裁片宽（图宽：tab_image →
//   tab_local_box → crop.image；0..1，列中心 = 该列各数字块外接框中心 x 的算术平均）。
// - 字形归一：块 bbox 内二值 mask（裁片墨/纸中点阈值切分，1=墨）→ 保持长宽比 area-average
//   缩放到 16x24 画布（letterbox，非字形区域 padding 0）→ 居中 → 对整张 16x24 做 5 抽头
//   高斯 σ≈0.8（左右/上下可分离，边缘复制）→ L2 归一 → 与模板做 cosine；accept_min /
//   margin_min 双闸（第一名模板分下限 + 第一名与第二名分差下限）。
// - 模板数据：16x24 行优先；每像素 2 个 hex 字符、6bit 量化 0x00–0x3f（768 字符/张）。
//   数字 0–9 每类 3 个软模板（1 中心 + 2 特殊变体）+ 闷音 X 3 个；冻结在
//   common/glyph_match/digit_templates.cpp，不再保留旧二值模板或膨胀变体。

#include <array>
#include <filesystem>
#include <span>
#include <string>
#include <optional>
#include <string_view>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure {

using common::Result;

// TAB 滑音记号类型（名字即 measure.json 的字符串形式）。
// 本期只由数字旁的几何斜线映射出前四种；shift/legato 需要斜线两端都有字母证据，
// 目前没有字母识别，因此不猜、不输出（枚举留给后续 IR/writer）。
enum class SlideKind {
    kIntoFromAbove,
    kIntoFromBelow,
    kOutUpwards,
    kOutDownwards,
    kShiftSlideTo,
    kLegatoSlideTo,
};

// SlideKind 的稳定名字（camelCase，如 "intoFromBelow"）；未知值返回空串。
std::string_view slide_kind_name(SlideKind kind);

// 一个 TAB 音：string 1 = 最低音弦（TAB 弦号，1..strings）；fret 0..99。
// tied = 被括号 `(n)` 夹住（连音/幽灵音记号，不重新弹）；mute = 闷音 x。
struct TabNote {
    int string{0};
    int fret{0};
    bool tied{false};
    bool mute{false}; // 闷音 X（M3b：SVG x.svg 模板识别，fret=0，不参与音高）
    // 数字左右两侧的滑音记号（同侧最多一条）；nullopt = 没有。见 tab/tab_slides.cpp。
    std::optional<SlideKind> slide_in;
    std::optional<SlideKind> slide_out;
};

// 同一 x 位置的一组 TAB 数字（和弦/单音）；x_ratio 见文件头归一化口径。
struct TabColumn {
    float x_ratio{0.0f};
    std::vector<TabNote> notes;
    double confidence{0.0}; // 列内各数字块模板分的最小值（0..1）
};

// 可解释性证据：检测到的数字块/括号/斜线/原因码原始框，供 dump/review 复核，不参与评分。
struct Evidence {
    std::string kind; // tab_digit / tab_tie / tab_mute / tab_slide / 原因码
    common::Rect box; // 裁片像素坐标
    double confidence{0.0};
    std::string label; // 可直接画在图上的短标签（"A:5" / "slide intoFromBelow A:2"）
    // 墨迹折线点（裁片像素坐标）：只有需要画线的证据（tab_slide）非空；空数组不序列化。
    std::vector<common::PointF> points;
};

// 决策 trace（B6，只观测、不参与判定）：head/rest 的检查/placement/模板规则评估记录。
// rule_id 稳定；scope = head|rest；target 为目标类别；evidence 为独立证据；check_kind 为
// 机制；score/threshold 是该规则主判据；passed 表示规则放行；accepted 表示该候选/决定
// 最终进入输出（无则记录命中为通过且保留）。cell 为显示格 index；page 在 measure 层固定
// -1（不读 crop.page，遵守输入白名单），由评估侧按 skeleton.measures[].page 回填。
// 不写入 staff.json/rests.json（保持旧 JSON 字节与 schema 不变），由 dump_staff/dump_rests
// 另写 <dir>/head_decision_trace.json / <dir>/rest_decision_trace.json（schema_version=2）。
struct DecisionTrace {
    std::string rule_id;
    std::string rule;
    std::string scope;    // "head" / "rest"
    std::string target;   // 目标类别，如 notehead.filled / rest.quarter
    std::string evidence; // 独立证据名，如 weighted_zncc / ellipse_interior_ink
    std::string
        check_kind; // 机制，如 interior_ink / coverage_narrow / off_staff_tolerance / hook_gate
    double score{0.0};
    double threshold{0.0};
    bool passed{false};
    bool accepted{false};
    std::string reason;
    int cell{0};
    int page{-1};
    std::optional<common::Rect> box; // 候选框（裁片像素）；cell 级检查可空
};

// 弃权原因：判不准时给原因码，不补音、不猜品位（不是错误）。
struct Abstain {
    std::string reason;
};

// 本层 warning（不依赖 skeleton 类型）：降级/无把握记录，不阻断；字段与 common::Warning 一致。
using Warning = common::Warning;

// 单个显示格的 TAB 读取结果。
// columns 为空 + abstain 无值 = 可扫但本格没有数字（休止/多小节格，正常情况，不算弃权）。
struct MeasureData {
    int index{0}; // 显示格 index（跨页连续，1 起）
    // 本格生效拍号（来自 skeleton 传播；0=未知）。当前只透传，供后续时值/写谱使用。
    int time_beats{0};
    int time_beat_type{0};
    std::vector<TabColumn> columns;
    std::vector<Evidence> evidence;
    std::optional<Abstain> abstain;
    std::vector<Warning> warnings;
};

// 逐格读取上下文：由 CLI 从 skeleton meta 构造。
struct MeasureContext {
    int strings{0};    // 弦数（= skeleton meta.string_count）
    int time_beats{0}; // 本格生效拍号（0=未知）；测量层只透传，不参与 TAB 读数
    int time_beat_type{0};
};

// 休止基类型；附点由 detect_rest_dots 写入 dotted/dot_count/dot_boxes。
// kSixtyFourth 只保留数据模型/写出兼容，当前检测器不产出。
enum class RestKind {
    kWhole,
    kHalf,
    kQuarter,
    kEighth,
    kSixteenth,
    kThirtySecond,
    kSixtyFourth,
    kUnknown,
};

// 一个休止字形。line_index/anchor_line 用五线自上而下索引 0..4；全=1、二=2。
struct StaffRest {
    RestKind kind{RestKind::kUnknown};
    common::Rect box;                     // 裁片像素
    float x_ratio{0.0f};                  // 框中心 x / 裁片宽
    int line_index{-1};                   // 最近线 0..4（所有类型）
    int anchor_line{-1};                  // 全=1，二=2；其它=-1
    bool full_bar{false};                 // 全休止且整小节
    std::vector<common::Rect> hook_boxes; // 十六/三十二分的额外钩框
    bool dotted{false};                   // 右侧有附点（dotted rest）
    int dot_count{0};
    std::vector<common::Rect> dot_boxes; // 附点框（绿染）
    double confidence{0.0};
};

// 单格休止读取结果：rests 只放已定类型；unknown 候选只进 evidence。
struct RestData {
    int index{0};
    std::vector<StaffRest> rests;
    std::vector<Evidence> evidence;
    std::vector<DecisionTrace> decision_trace; // B6 只观测；见 dump_rests
    std::optional<Abstain> abstain;
    std::vector<Warning> warnings;
};

// 符头：先于休止检测。位置只允许线上/线间（相邻线正中央）。
enum class NoteHeadFill { kFilled, kHollow };

// 小节内临时记号（调号已被骨架层裁掉，不在此列）。
enum class AccidentalKind { kSharp, kFlat, kNatural };

struct Accidental {
    common::Rect box; // 裁片像素
    AccidentalKind kind{AccidentalKind::kSharp};
    int notehead_index{-1}; // 右侧被修饰的符头下标；-1=未关联
    float center_x{0.0f};
    float center_y{0.0f};
    float confidence{0.0f};
};

// 附点（augmentation dot）：只产出已关联到符头的点；双附点各一条。
struct DotMark {
    common::Rect box; // 裁片像素
    int notehead_index{-1};
    float center_x{0.0f};
    float center_y{0.0f};
    float confidence{0.0f};
};
enum class NoteHeadPosition { kOnLine, kInSpace };

struct NoteHead {
    common::Rect box; // 裁片像素
    float cx{0.0f};
    float cy{0.0f};
    int line_index{-1};  // 五线 0..4；<0=上方延伸，>4=下方延伸
    int space_index{-1}; // 0..3；<0=上方延伸，>3=下方延伸；线上时 -1
    NoteHeadPosition position{NoteHeadPosition::kOnLine};
    NoteHeadFill fill{NoteHeadFill::kFilled};
    float width_deg{0.0f};
    float height_deg{0.0f};
    float angle_deg{0.0f};
    // 匹配模板的椭圆几何（全轴长/角度，deg）。review 直接按它画符头椭圆，
    // 不再用 box+angle 反解（bbox 与模板角不一定几何自洽，反解会出现极扁椭圆）。
    float ellipse_width_deg{0.0f};
    float ellipse_height_deg{0.0f};
    float ellipse_angle_deg{0.0f};
    float aspect{0.0f};
    float confidence{0.0f};
    bool dotted{false}; // 符头右侧有附点（dot_count 个）
    int dot_count{0};
    std::optional<AccidentalKind> accidental; // 同列前置临时记号；nullopt=没有
};

// layer 1 = 最靠符干自由端；同一条梁由多根 stem 贡献时只保留一条 BeamMark。
struct BeamMark {
    std::array<common::PointF, 4> quad{}; // 左上/右上/右下/左下
    int layer{1};
    std::vector<int> stems;
};

// 一条符尾：中心线按自由端→符头排序；每条符尾独立成实例。
struct FlagMark {
    int stem_index{-1};
    int hook_index{1};                      // 1 = 最外层
    std::vector<common::PointF> centerline; // 裁片坐标
    std::vector<common::PointF> ink;        // 实际符尾墨迹像素（裁片坐标）
    common::Rect box;                       // 符尾墨迹框，不含 stem
};

// 五线谱连音弧：tie（同音高延音）或 slur（不同音高连奏）。本格内两端都关联符头；
// 跨小节弧由 staff 阶段补检，挂在左格，另一端 from_head/to_head 为 -1。
struct ConnectorMark {
    std::string kind;                   // "tie" / "slur"
    int from_head{-1};                  // noteheads 下标（左）
    int to_head{-1};                    // noteheads 下标（右）
    common::Rect box;                   // 弧墨迹框（裁片像素）
    std::vector<common::PointF> points; // 弧墨迹折线（左→右，裁片像素，每列取均值）
};

// 五线谱侧的滑音斜线（与 TAB slide 分开：它是 staff 墨迹符号，不是 TAB 数字旁的斜线）。
struct StaffSlide {
    int from_head{-1}; // 关联的符头下标；单侧斜线另一端为 -1
    int to_head{-1};
    common::Rect box;                   // 斜线墨迹框（staff 裁片像素）
    std::vector<common::PointF> points; // 斜线折线，左→右
};

// staff 侧融合后的 pair slide（本格内两端都有符头、且两端不同）：
//   legato_slide = 同一端点链上的 slide 线 + 连音弧（legato 滑音语义）
//   shift_slide  = slide 线、无连音弧（shift 滑音语义）
// 单侧斜线不在这里，只在 StaffSymbols.slides（原始证据）里。
enum class StaffSlidePairKind {
    kLegatoSlide,
    kShiftSlide,
};

struct StaffSlidePair {
    StaffSlidePairKind kind{StaffSlidePairKind::kShiftSlide};
    int from_head{-1}; // noteheads 下标（左）
    int to_head{-1};   // noteheads 下标（右），与 from_head 不同
    common::Rect slide_box;
    std::vector<common::PointF> slide_points;
    // 仅 legato_slide 有弧几何；shift_slide 为空。融合后该弧不再进 connectors。
    std::optional<common::Rect> arc_box;
    std::vector<common::PointF> arc_points;
};

// 符干：只在符头上下找；一个 stem 可挂同 x 的多个符头（和弦）。
struct Stem {
    common::Rect box;
    float x{0.0f};
    float y_top{0.0f};
    float y_bottom{0.0f};
    bool up{false};
    float length_deg{0.0f};
    std::vector<int> notehead_indices;
    int beam_layers{-1}; // derived：-1 未定，0 无梁，1..3 层
    int flag_hooks{-1};  // derived：-1 未定，0 无符尾，1..3 钩
    float confidence{0.0f};
};

// staff 各子步骤耗时（ms）：仅性能观测，不参与任何判定；由 CLI 汇总进 staff.done。
struct StaffSymbolTimings {
    double preprocess{0.0};            // 灰度化 + Otsu 二值化
    double prefilter{0.0};             // 内容 bbox（findNonZero 全格扫描）
    double template_solid{0.0};        // 实心符头模板 NCC
    double template_hollow_small{0.0}; // 小号空心（全/二分）
    double template_hollow_large{0.0}; // 大号空心（全音符）
    double candidates{0.0};            // 命中点复核（补洞/覆盖率/实心度）
    double postprocess{0.0};           // 网格吸附 / ♭ / 高度与形状门 / 去重
    double stems{0.0};                 // 符干搜索
    double beams{0.0};                 // 横梁搜索
    double flags{0.0};                 // 符尾搜索
    double accidentals{0.0};           // 临时记号模板匹配
    double dots{0.0};                  // 附点检测
    double connectors{0.0};            // tie/slur 弧检测

    StaffSymbolTimings& operator+=(const StaffSymbolTimings& other) {
        preprocess += other.preprocess;
        prefilter += other.prefilter;
        template_solid += other.template_solid;
        template_hollow_small += other.template_hollow_small;
        template_hollow_large += other.template_hollow_large;
        candidates += other.candidates;
        postprocess += other.postprocess;
        stems += other.stems;
        beams += other.beams;
        flags += other.flags;
        accidentals += other.accidentals;
        dots += other.dots;
        connectors += other.connectors;
        return *this;
    }
};

// staff 候选计数（仅观测，不参与任何判定；由 CLI 汇总进 staff.done.counts）。
struct StaffSymbolCounts {
    int thresholded{0};    // 过 NCC 阈值的候选点（按模板累加）
    int local_max{0};      // 通过稀疏局部极大的点
    int verified{0};       // 进入复核（补洞/覆盖率/实心度）的点
    int hollow_checked{0}; // 进入空心判定的点（拥有 ellipse/findContours 复核）
};

struct StaffSymbols {
    int index{0};
    std::vector<NoteHead> noteheads;
    std::vector<Stem> stems;
    std::vector<BeamMark> beams; // 横梁层几何；不复制 stem 几何
    std::vector<FlagMark> flags; // 符尾几何；stem.flag_hooks 是派生层数
    // 融合后只剩独立 tie/slur 弧；被 legato_slide 消费的弧不在这里。按 (from_head, to_head) 排序
    std::vector<ConnectorMark> connectors;
    std::vector<StaffSlide> slides; // staff 侧滑音斜线原始证据（TAB slide 在 MeasureData）
    std::vector<StaffSlidePair>
        slide_pairs;                     // 融合后的 legato/shift pair；按 (from_head, to_head) 排序
    std::vector<Accidental> accidentals; // 小节内 ♯/♭/♮（模板匹配），已关联符头
    std::vector<DotMark> dots;           // 已关联符头的附点（双附点各一条）
    std::vector<Evidence> evidence;
    std::vector<DecisionTrace> decision_trace; // B6 只观测；见 dump_staff
    std::vector<Warning> warnings;
    StaffSymbolTimings timings;
    StaffSymbolCounts counts;
};

// T16：一个 kept staff 行的符号 + 行身份/元数据（不合并多行）。symbols 几何在本行
// row-local 帧（相对该行 row image 左上角；目标行的 row-local 即目标 staff 子图帧）。
// 元数据直接透传 skeleton::MeasureRow（T15）；clef/key 只代表该行 header 证据，
// 全曲 effective 传播属 T23（下游不得用全局 meta.clef/key 代替）。
// rests 是 T17 per-row 休止（crop.image 帧，同 MeasureCell.rests；由 read_measure_rows 填）；
// 目标行目标链休止仍走 read_rests/MeasureResult。symbols=row-local，rests=crop.image 帧。
struct StaffRowSymbols {
    int index{0};      // cell index（显示格）
    int row_index{-1}; // SystemLayout.rows 下标
    int staff{0};      // 轨内 staff 下标（0 起）
    common::TrackId track;
    common::Instrument instrument{common::Instrument::kUnknown};
    std::optional<int> transpose_semitones; // 有效移调；目标 bass = -12
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    int key_fifths{0};
    bool key_explicit{false};
    bool target{false};
    StaffSymbols symbols;
    std::optional<RestData> rests; // T17：per-row 休止（crop.image 帧，不合并）
};

// 残差墨迹审计（运行时覆盖自检）：只报告“检出符号解释不了的墨迹”，不猜音符、不补音。

// 归一化审计指标（task-36）：分母只用内容墨迹/已检符号数，避免整页像素/分辨率影响。
// P2-8：恒零的 site/attachment/clipped/by_label/suppressed_by 兼容字段已删除。
struct CoverageMetrics {
    double unexplained_ink_rate{0.0}; // residual_ink / (residual_ink + symbol_ink)
    double explained_coverage{0.0};   // symbol_ink / (symbol_ink + residual_ink)
    double mask_coverage_hard{0.0};
    double mask_coverage_soft{0.0};
    double mask_coverage_symbol{0.0};
    double mask_coverage_ui{0.0};
    double mask_coverage_header{0.0};
    double mask_undercover_rate{0.0}; // symbol mask 邻近未覆盖 ink / (undercovered+symbol_ink)
    // 原始计数（供 summary 聚合；不参与判定）。
    int residual_ink_pixels{0};
    int symbol_ink_pixels{0};
    int residual_components{0};
    int detected_symbol_count{0};
};

struct CoverageAudit {
    int index{0};                    // 显示格 index
    double uncovered_ink_ratio{0.0}; // 残差墨迹 / 有效字形墨迹（0..1）
    std::vector<Warning> warnings;
    CoverageMetrics metrics; // 归一化指标（只读观测）
};

// 残差审计参数（单位：deg = 谱线间距）。
struct AuditOptions {
    double min_uncovered_ratio{0.06}; // uncovered_ink warning 阈值
    bool operator==(const AuditOptions&) const = default;
};

// 单格残差墨迹审计：从 input.image 二值墨迹里扣掉谱线/TAB 线/行外区域/饱和彩色 UI/
// 已检出符号，剩下的连通域即“未被解释的墨迹”，按形状粗分类并给 warning。
// 输入非法（空图/deg<=0）不算失败：返回空 audit（不静默，走 warnings 由调用方记录）。
Result<CoverageAudit> audit_measure(const skeleton::MeasureInput& crop, const MeasureData& data,
                                    const RestData& rests, const StaffSymbols& symbols,
                                    const AuditOptions& options);

// 符头/符干阈值；长度单位 deg。先给默认值，后续由 P+真实字体标定。
struct StaffSymbolOptions {
    struct NoteHeads {
        double line_tol_deg{0.20};
        double space_tol_deg{0.22};
        // 合法谱线外符头（上方/下方延伸音）：网格已按边缘间距外推，但外推位附近允许更松容差；
        // 只对“谱线外实心墨证据”够强且离谱外线不超过 max_gap 的候选生效（da_shi cell127/128）。
        // off_staff_min_evidence 对应 head_scan 的椭圆内部实心墨占比（0–1）。
        double off_staff_tol_deg{0.55};
        double off_staff_min_evidence{0.78};
        double off_staff_max_gap_deg{4.0};
        double outer_ring_scale{1.30};     // 外圈白环检查：椭圆放大倍数
        double outer_ring_white_min{0.55}; // 外圈（排除谱线行）白像素比例下限
        double dedup_dist_ratio{0.60};
        bool operator==(const NoteHeads&) const = default;
    } noteheads;

    struct Stems {
        double group_x_tol_deg{0.25};   // 和弦按符头 cx 分组容差；同组共享一根符干
        double length_min_deg{2.0};     // 符干最小长度；core 过滤和最终 band 各检查一次
        double x_right_min_ratio{0.20}; // 搜索窗内缘 = 组左 + ratio×组宽（向上/向下共用）
        double x_right_max_deg{0.90};   // 搜索窗向左右两侧外扩上限（历史名，左右都用）
        double width_max_deg{0.45};     // 符干带最大宽度；超过视为横梁/宽块
        double ink_coverage_min{0.90};  // 符干沿途暗行覆盖率下限：几乎全墨、不能留空白
        double drift_max_deg{0.20};     // 各列相对 core（最长）列自由端 y 差；不是 x 漂移
        double attach_gap_deg{0.45};    // 带中心到符头椭圆顶点的最大 x 距离
        // 符干断口容差（deg，相对 staff spacing）：列追踪超过即停止，唯一判定点。
        double gap_deg{0.15};
        bool operator==(const Stems&) const = default;
    } stems;

    // 横梁：从 stem 自由端向符头扫；单位 deg；见 docs/archive/plan/20261122beams_plan.md。
    struct Beams {
        double scan_max_deg{2.2};  // 从 stem 自由端向符头方向的最大扫描距离
        double lead_in_deg{0.2};   // 预测 y 到首个暗 run 的允许偏移
        double min_width_deg{0.8}; // 第一层梁最小宽度（逐 stem 首层计数）；非 build_band 宽度门
        double slope_tol{0.25};    // 上下边斜率差上限；≥4 个梁厚样本时 adaptive 按梁厚放大
        // thickness_min/max_deg 是初始厚度门；≥4 个梁厚样本时 adaptive 会覆盖：
        // min 可降到 0.5×量得厚度，max 可升到 1.1×量得厚度。
        double thickness_min_deg{0.25};
        // 视频里 16 分的双梁会糊成一条厚梁（实测 yuai deg21 时 15px≈0.71deg），
        // 上限留到 0.80 才认得出；粗条/黑块没有两端符干，靠成对判据挡住。
        double thickness_max_deg{0.80};
        // 贴谱线判定：run 中心到任一谱线 y 的距离上限（deg）。实测谱线行厚中位 0.05deg、
        // p95 0.118deg，0.10deg≈2× 中位线厚，覆盖光栅/AA。
        double on_staff_line_tol_deg{0.10};
        // 贴谱线细 run 丢弃：垂直厚度 < 本比例 × thickness_min_deg（×slope_factor）的贴线 run
        // 不入层。实测真梁 1.08–2.35×（p50 2.0×）、on-line accepted 无 <1.0×；被丢的 0.5–1.0×
        // 带是 1–14px 跨线竖片（未成梁），关掉此门合成 M27 丢第二层梁。
        double on_staff_line_thin_ratio{1.0};
        double thickness_min_ratio{1.5}; // 梁厚/符干宽下限；只卡“梁比符干还薄”
        double max_stack_gap_deg{0.6};   // 同一 stem 柱上相邻梁层之间允许的最大间隙
        int max_layers{3};               // 最多梁层数；pair 扫描与层计数/灰度补层共用
        // 非源 stem 的 x 认领容差；源 stem 用 max(attach_tol_deg, orphan_tol_deg) 且跳过 y 门。
        double attach_tol_deg{0.15};
        double attach_band_deg{0.50}; // 非源 stem 自由端到梁中心线的 y 容差
        // 源 stem x 容差下限 + 无主 band 的源 stem 救援容差；0.25deg≈4.25px@deg17，
        // 对应梁墨从符干右侧起画、x0 右移约 3–4px（pair.cpp assign_stems）。
        double orphan_tol_deg{0.25};
        // 初始最大成对间距；≥2 个间距样本时 adaptive 按 max(option, 1.5×中位间距) 放大。
        double max_pair_gap_deg{15.0};
        // 成对符干最小间距（deg）：<1px 视作同一列抗锯齿；按 deg 归一化后 P/V 同一含义。
        double min_pair_gap_deg{0.06};
        // stem 框宽/deg 统一夹在该区间：pair 用两端框宽，adaptive/merge 用全格框宽中位；
        // stem_px>=1 自带 1px AA 下限，默认 [0.08,0.15]。
        double stem_width_min_deg{0.08};
        double stem_width_max_deg{0.15};
        double max_column_gap_deg{0.25}; // pair 分列与 merge 的最大列间隙
        // build_band 默认最小宽度、后续层（layer>0）下限；≥2 个间距样本时 adaptive 可缩到
        // 0.5×中位间距（至少 2px）。
        double min_layer_width_deg{0.15};
        double thickness_layer_tolerance{0.20}; // 层归属：偏离该 stem 中位厚度的比例上限
        // 唯一 coverage 门：polygon 整体墨迹覆盖率下限（逐列两门在 10 个 dev 单元 3583 band 中
        // 无边际贡献，已删）。
        double min_ink_coverage{0.80};
        bool operator==(const Beams&) const = default;
    } beams;

    // 符尾：从连通块真实墨迹提取，按白色空腔数拆钩；见 docs/archive/plan/20261124flag_bay_plan.md。
    // max_len/max_width 是 ROI 搜索边界；其余是接受阈值（原 flag_internal/scan/bays 的
    // constexpr/字面量迁入）。机械光栅 floor、根搜索 pad、bay margin、barrier 半径、细横线
    // run 长度、最多 2 bay / 3 hook 仍为内部实现常量，不是可调参数。
    // 只在 beam_layers==0 的 stem 上运行；beam_layers>0 直接 0，未知(<0) 跳过。
    struct Flags {
        double max_len_deg{4.0};                 // ROI：从 stem 自由端向符头方向的最大纵向长度
        double max_width_deg{1.5};               // ROI：从 stem 右侧向外的最大横向宽度
        double min_root_area_deg2{0.015};        // 根部连通块面积下限（0.015×17²≈4.3px²）
        double min_ink_area_deg2{0.042};         // 拆钩总墨量 / bay 计数入口面积下限
        double min_group_area_deg2{0.028};       // 清理谱线后总墨量 / 拆钩后每组墨量下限
        double min_box_deg{0.24};                // ROI/根块/bay 最小边长（0.24×17≈4.1px）
        double min_glyph_width_deg{0.55};        // 符尾清理后 bbox 最小宽
        double min_glyph_height_deg{0.90};       // 符尾清理后 bbox 最小高
        double bay_thickness_min_deg{0.18};      // 钩间白区厚度下限
        double bay_thickness_max_deg{0.60};      // 钩间白区厚度上限
        double bay_mask_max_thickness_deg{0.18}; // bay 屏障中可穿越细横线厚度上限
        double min_barrier_thickness_deg{0.06};  // bay 围栏厚度下限
        double bay_min_area_deg2{0.04};          // bay 面积下限
        double bay_max_area_fraction{0.55};      // bay 面积 / bbox 上限
        double bay_min_contact_ratio{0.10};      // 接触像素 / 周长下限
        int bay_min_barrier_count{3};            // 围栏厚度均值的接触点数量下限
        bool operator==(const Flags&) const = default;
    } flags;

    // 五线谱侧滑音斜线：去谱线/符干/梁/尾后按连通域拟合直线，端点贴符头才关联；
    // 与 TAB slide 独立（TAB 斜线在 MeasureData）。长度/间隙单位 deg。
    struct Slides {
        double min_angle_deg{10.0};  // 斜线与水平线的夹角下限（staff/TAB 统一 10°–75°）
        double max_angle_deg{75.0};  // 夹角上限（更陡的是符干/小节线）
        double min_length_deg{0.45}; // 斜线最小跨度
        // 符头对之间的 slide 线最小跨度：实测真 pair（v4/tenshi）1.9–2.8deg；弧端/♯ 残片
        // 这类假 pair 候选 ≤1.3deg。单侧斜线仍用 min_length_deg。
        double pair_min_length_deg{1.5};
        double min_fill{0.04};           // 外接框填充率下限（排除点状噪声）
        double max_fill{0.38};           // 填充率上限（实心字形/圆点）
        double max_thickness_deg{0.35};  // 面积/跨度得到的平均厚度上限
        double max_residual_deg{0.12};   // 连通域到拟合直线的最大垂距（排除弯弧）
        double merge_gap_deg{0.7};       // 被谱线切断的同一直线段合并间隙
        double merge_angle_tol_deg{8.0}; // 合并时的方向一致性容差
        double head_gap_x_deg{3.0};      // 端点 x 距符头框的水平上限
        double head_gap_y_deg{2.0};      // 端点 y 距符头框的垂直上限
        double head_overlap_max{0.35};   // 斜线框与符头框重叠上限（超过=符头笔画）
        bool operator==(const Slides&) const = default;
    } slides;

    // 连音弧（tie/slur）：去谱线/符干/梁/尾后找细弧，两端关联相邻符头；
    // 长度单位 deg（五线间距），见 connector_scan.cpp。edge_tol 按 gallery deg=17 标定：
    // 高声部 tie 的弧端离符头框边缘约 0.7–0.78deg（建议值 0.5 会漏），故取 0.8。
    struct Connectors {
        double head_x_tol_deg{0.9}; // 端点 x 距符头中心的上限
        // 端点 y 距符头中心的上限：GP8 的 slur/legato 长弧常画在符干/横梁上方，端点可高出
        // 符头中心 5–6deg（v4 bar25 实测 ~5.7deg）；x 仍贴同一符头列（head_x/edge_tol）约束。
        double head_y_tol_deg{6.0};
        double min_span_deg{0.8}; // 两符头/弧的最小水平跨度
        // 最大水平跨度：整小节/半小节长 slur 与 GP8 legato 长弧可横跨 4–8 个符头；
        // v4 stress 实测 legato 弧跨度 13.8deg、整小节 slur 约 28deg，故上限放到 40deg
        // （> 小节宽度上限，仍由端点贴符头/厚度/bow/平滑性门约束，不靠跨度截断长弧）。
        double max_span_deg{40.0};
        // 弧外接框高上限：GP8 长 legato 弧/整小节 slur 明显高于短连音弧；v4 stress 实测
        // legato 弧高约 4.4deg、整小节 slur 约 5–6deg，放到 6.0deg（仍远小于谱表/符干高，
        // 由 bow/厚度/轨迹平滑/端点贴符头约束，不靠高度截断长弧）。
        double max_height_deg{6.0};
        double min_thickness_deg{0.08}; // 弧厚度下限（逐列墨迹数的中位）
        double max_thickness_deg{0.30}; // 弧厚度上限（V 视频帧模糊加粗；P 扫描约 0.1–0.15deg）
        double fill_max{0.45};          // 外接框填充率上限（细弧 vs 实心字形）
        double edge_tol_deg{1.0};       // 端点 x 距符头框边缘的上限（V 视频弧端常被截短）
        double min_bow_deg{0.06};       // 弧顶偏离两端连线的下限（排除直线/谱线）
        // 轨迹平滑性：逐列墨迹均值 y 的相邻跳变上限。连音弧一定是平滑弧线，实测真弧
        // 逐列跳变 ≤0.07deg（staff_gallery 8 条 TP），而把符头/横梁残迹串起来的折线可达
        // 0.58deg（parade M2 的 2 条 FP）；0.20deg 留 3 倍余量，不收紧 span/端点参数。
        double max_point_step_deg{0.20};
        bool operator==(const Connectors&) const = default;
    } connectors;

    // 小节内临时记号：连通域候选 → ♯/♭/♮ 模板匹配 → 关联右侧符头。
    struct Accidentals {
        double width_min_deg{0.30};
        double width_max_deg{1.60};
        double height_min_deg{1.45};
        double height_max_deg{3.20};
        double area_min_deg2{0.03};
        double aspect_min{0.15};
        double aspect_max{0.90};
        double coverage_min{0.82};
        double precision_min{0.78};
        double score_min{0.86};
        double margin_min{0.02}; // 第一名与第二名模板分之差下限
        double notehead_dy_max_deg{0.45};
        double flat_dy_max_deg{0.80};        // ♭ 字形碗心定位误差比 ♯/♮ 大
        double notehead_dx_max_deg{2.50};    // 临时记号右缘到符头中心的最大距离
        double notehead_overlap_max{0.40};   // 与符头框重叠比例超过则不候选
        double flat_bottom_offset_deg{0.35}; // ♭ 碗心≈音高：bbox 底边向上该值得到锚点 y
        bool operator==(const Accidentals&) const = default;
    } accidentals;

    // 附点：小圆点候选，按“符头右侧、同空间中心”关联；线上音符的附点在线上方间。
    struct Dots {
        double width_min_deg{0.12};
        double width_max_deg{0.62};
        double height_min_deg{0.12};
        double height_max_deg{0.62};
        double area_min_deg2{0.01};
        double area_max_deg2{0.30};
        double aspect_min{0.55};
        double aspect_max{1.80};
        double notehead_dx_min_deg{0.75}; // 附点中心相对符头中心的最小水平距离
        double notehead_dx_max_deg{2.50}; // 临时记号右缘到符头中心的最大距离
        double notehead_dy_max_deg{0.40};
        double line_dot_offset_deg{0.50}; // 线上音符：附点在线上方的空间中心
        int max_dots_per_note{2};
        bool operator==(const Dots&) const = default;
    } dots;

    bool operator==(const StaffSymbolOptions&) const = default;
};

// 读一个显示格的目标 staff 行符头与符干。先完成本格全部符头，再进入符干。
// 单 staff 旧路径零变更；多行 crop 只读 row.target 目标行（不合并；目标缺失/歧义报错）。
Result<StaffSymbols> read_staff_symbols(const skeleton::MeasureInput& crop,
                                        const StaffSymbolOptions& options);

// T16：逐 kept staff 行读取符号（不合并；每行 row-local 帧 + 元数据）。rows 为空（legacy）
// 时返回单行兜底（目标行，元数据缺省）；多行 >1 staff 且 0/>1 target 报 E_MEASURE_FAILED。
// 行读失败返错；阶段编排 read_staff_cells 用内部逐行入口隔离非目标行失败。
Result<std::vector<StaffRowSymbols>> read_staff_rows(const skeleton::MeasureInput& crop,
                                                     const StaffSymbolOptions& options);

// 跨小节 tie/slur：相邻小节 staff 图拼回一张补检跨边界弧，追加到右侧（tie_in 所在）小节；
// from_head/to_head 只填本小节能索引的一端，另一端 -1。neighbors[i] 是 (crops[i], crops[i+1])
// 的 MeasureNeighbor（通常长度 = crops.size()-1）；只补 (i, i+1) 对，read_staff_cells 已调用。
void complete_cross_measure_connectors(std::span<const skeleton::MeasureInput> crops,
                                       std::span<const skeleton::MeasureNeighbor> neighbors,
                                       std::span<StaffSymbols> symbols);

// 休止全局阈值：结构候选、碎片合并与辅助门。长度单位为五线间距 deg。
// whole/half 是线位锚定的小矩形（矩形门在 rest_decision.hpp）；四分/八分/十六/三十二分走
// 模板匹配（模板门在 rest_template_match.cpp）。休止不再有按类型展开的配置槽位。
struct RestThresholds {
    struct Global {
        double band_pad_deg{0.5};
        double merge_overlap{0.35};
        double merge_gap_deg{0.6};
        double min_area_deg2{0.02};
        double min_width_deg{0.35};
        double max_width_deg{1.7};
        double min_height_deg{0.18};
        double max_height_deg{3.6};
        double tab_pad_deg{0.55};
        bool operator==(const Global&) const = default;
    } global;

    bool operator==(const RestThresholds&) const = default;
};

struct RestOptions {
    RestThresholds thresholds;
    bool operator==(const RestOptions&) const = default;
};

// 读一个显示格的五线谱休止。输入非法 -> E_MEASURE_FAILED；tab.abstain 非空时放弃 TAB 闸
// （不返回整格 Abstain），仍按结构信号读；单个候选判不准只进 evidence，不猜。
Result<RestData> read_rests(const skeleton::MeasureInput& crop, const MeasureData& tab,
                            const RestOptions& options, const StaffSymbols* symbols = nullptr);

// 算法阈值：TAB 数字/滑音/模板阈值已内聚为本文件默认值，不再从 configs/measure.toml 覆盖；
// 用户可配项只剩 [measure.rests]（见 load_rest_options）。单位注释里的“弦距”= TAB tab_spacing。
struct MeasureThresholds {
    // tab_digits.cpp：TAB 数字块扫描与弦号分配。
    struct TabDigits {
        double band_pad_deg{0.5}; // tab_lines 带上下各放宽（弦距）
        // M3 统一比例带（P/V 共用）：宽/高都是 TAB 弦距的倍数；P/V 差异只留成像域处理。
        double block_width_min_deg{0.25};  // 数字块宽带下限（弦距）
        double block_width_max_deg{0.80};  // 数字块宽带上限（弦距）
        double block_height_min_deg{0.68}; // 数字块高带下限（弦距）
        double block_height_max_deg{1.00}; // 数字块高带上限（弦距）
        double block_min_area_deg2{0.03};  // 数字块面积下限（弦距^2）
        double glyph_gap_deg{0.35};        // 同块多字形合并的最大间隙（弦距）
        double string_center_max_deg{0.5}; // 块中心离最近弦线超过该值不判弦号（弦距）
        double slide_height_ratio{0.82};   // 滑弦斜线剔除：高 < 同弦中位高 x 该比例
        double slide_width_ratio{0.90};    // 滑弦斜线剔除：宽 < 同弦中位宽 x 该比例
        bool operator==(const TabDigits&) const = default;
    } tab_digits;

    // tab_slides.cpp（M3c）：TAB 滑音斜线；长度/间隙以 TAB 弦距为单位，角度单位为度。
    struct TabSlides {
        double min_angle_deg{10.0};    // 斜线角度下限（更小是弦线；staff/TAB 统一 10°–75°）
        double max_angle_deg{75.0};    // 斜线角度上限（更大是小节线/符干）
        double min_length_deg{0.5};    // 最短斜线长度；Hough 也用它做 minLineLength
        double max_link_gap_deg{1.2};  // 斜线到数字块的最大水平间隙
        double max_center_dy_deg{1.5}; // 斜线中心与数字块中心的最大纵向偏差
        double self_overlap{0.5};      // 线段外接框与数字块重叠比例超过即视为数字笔画
        double hough_gap_deg{0.2};     // Hough 断线间隙（也是 Hough 投票阈值系数）
        bool operator==(const TabSlides&) const = default;
    } tab_slides;

    // common/glyph_match（GlyphClassifier）：0-9 模板分类双闸；归一化画布 16x24（见文件头口径）。
    struct Glyphs {
        double accept_min{0.75}; // 模板分下限（0..1）
        double margin_min{0.02}; // 第一名与第二名分差下限（0..1；沿用旧 v0 口径 0.02）
        bool operator==(const Glyphs&) const = default;
    } glyphs;

    // columns（装配）：同列判定与列内去重。
    struct Columns {
        double chord_gap_deg{0.5}; // 相邻数字块中心 x 差 <= 该值（弦距）视为同一列/和弦
        bool operator==(const Columns&) const = default;
    } columns;

    bool operator==(const MeasureThresholds&) const = default;
};

struct ReadOptions {
    MeasureThresholds thresholds;
    bool operator==(const ReadOptions&) const = default;
};

// 返回默认 ReadOptions：阈值已内聚为算法常量，[measure] 段当前没有可读键；
// 用户可配的 [measure.rests] 由 load_rest_options 读取。
Result<ReadOptions> load_options(const common::Json& config);

// 从 [measure.rests] 段读取休止全局参数；缺段/缺键回退默认值，坏类型/未知键（含已移除的
// types）返回 E_CONFIG_ERROR。
Result<RestOptions> load_rest_options(const common::Json& config);

// 读一个显示格的 TAB。输入非法（空图/deg<=0/上下文非法/tab_lines 非法）-> E_MEASURE_FAILED；
// tab_lines 弦数与 context.strings 不匹配 -> abstain；整格不可扫 -> abstain（带原因码）；
// 单个数字块判不准只进 evidence（原因码），不猜品位。
//
// 输入契约（A12-2）：read_measure 只收 skeleton::MeasureInput（image 由 tab_image/tab_local_box/
// image 选择、tab_lines、slide_margin_*、deg、index）；不读 staff_lines 与页面/全局字段。
Result<MeasureData> read_measure(const skeleton::MeasureInput& crop, const MeasureContext& context,
                                 const ReadOptions& options);

// A2：失败项（整格/子步骤），不静默丢。stage = measure（TAB 整格失败）/ rests / audit /
// staff；code 为 common::ErrorCode 稳定名（如 E_MEASURE_FAILED），message 人类可读。
// measure.json 的 cell_failures 与 CLI measure.done 的聚合都由 cell.failures 派生。
struct CellFailure {
    int index{0};
    std::string stage;
    std::string code;
    std::string message;
};

// A2：audit 是否执行。kNotRequested=产品路径不要求；kSkippedMultiRest=多小节休止格按
// 契约跳过（audit 记 audit_skipped_multi_rest）；kSkippedCellFailure=TAB 整格失败未到
// audit；kSkippedMissingInputs=调用方没给该格 staff 符号（audit 记 audit_inputs_missing，
// 不能拿空符号跑完再标 kExecuted）；kExecuted/kFailed=audit_measure 已执行并成功/返回
// Error（cell.audit 有值）。
enum class CellAuditState {
    kNotRequested,
    kSkippedMultiRest,
    kSkippedCellFailure,
    kSkippedMissingInputs,
    kExecuted,
    kFailed,
};

// 单格完整结果：TAB/休止/残差审计同属一个显示格，放在同一容器元素内由 cells 结构对齐。
// 子结果可空（未产出该格结果）；整格失败仍在 cells 占位并带 failures；index() 是唯一入口。
struct MeasureCell {
    std::optional<MeasureData> measure;
    std::optional<RestData> rests;
    std::optional<CoverageAudit> audit;
    std::vector<CellFailure> failures; // A2：整格/子步骤失败；空=无失败
    // A2 运行期观测（不进 dump）：是否尝试读 TAB、audit 状态与逐格耗时；CLI 汇总事件用。
    bool read_attempted{false};
    CellAuditState audit_state{CellAuditState::kNotRequested};
    double read_ms{0.0};
    double rests_ms{0.0};
    double audit_ms{0.0};

    int index() const {
        if (measure.has_value()) {
            return measure->index;
        }
        if (rests.has_value()) {
            return rests->index;
        }
        if (audit.has_value()) {
            return audit->index;
        }
        if (!failures.empty()) {
            return failures.front().index;
        }
        return 0;
    }
};

// 整曲结果容器：read_measure_cells（或测试手工）聚合逐格结果的产物。
// 每个显示格一个 MeasureCell（含整格失败占位）；dump 只读 cells，不接触 skeleton。
struct MeasureResult {
    std::vector<MeasureCell> cells;
};

// A2 阶段汇总（单源）：measure.json.summary 的 TAB 口径与 CLI measure.done 的完整摘要共用。
// cells/columns/notes/abstained 同旧 detail::summarize；rests=休止总数；failures=TAB 整格失败数；
// audit_warnings=有 audit 的 cell 的 warnings 和（含 audit_skipped_multi_rest）。
struct MeasureSummary {
    int cells{0};
    int columns{0};
    int notes{0};
    int abstained{0};
    int rests{0};
    int failures{0};
    int audit_warnings{0};
};
MeasureSummary summarize(const MeasureResult& result);

// 全部失败项（按 cells 顺序）；measure.json 的 cell_failures 与 CLI measure.done 同源。
// 空数组（无失败）时调用方不写该字段，保持旧 JSON 字节。
common::Json cell_failures_json(const MeasureResult& result);

// A2/A12-2 阶段显式输入：time_* 只透传到 MeasureData.time；multi_rest_count>1 按多小节
// 休止格处理。调用方按 skeleton.measures 同序提供，measure 层不直接读 view-only 字段。
struct MeasureCellInput {
    int time_beats{0};
    int time_beat_type{0};
    int multi_rest_count{1};
};

// A2 阶段读入选项：TAB/休止/审计参数 + 是否执行 audit（产品路径 false=不跑 audit）。
// 多小节休止格即使 run_audit=false 也记 audit_skipped_multi_rest 与 kSkippedMultiRest。
struct MeasureCellsOptions {
    ReadOptions read;
    RestOptions rests;
    AuditOptions audit;
    bool run_audit{false};
    std::filesystem::path
        training_dump_dir; // --dump-training-glyphs：训练候选导出目录（默认空=关闭）
};

// A2 阶段编排：读本窗口全部显示格（TAB→休止→审计）。多小节休止/无 TAB（string_count<=0
// 时 tab_row_missing）/audit 调度在层内完成；cells 与 window.measures 同序（全局 index），
// 整格失败进 cells[].failures；inputs 为空=全部单小节且 time=0，非空须同长；staff 按 index 供用。
Result<MeasureResult> read_measure_cells(const skeleton::ScoreMeta& meta,
                                         const skeleton::MeasureCropWindow& window,
                                         std::span<const MeasureCellInput> inputs,
                                         const MeasureCellsOptions& options,
                                         std::span<const StaffSymbols> staff_symbols = {});

// A2 窗口 staff 读取结果：symbols 与窗口 crops 一一对应，仅含目标 staff 行（多小节休止/
// 失败格为空且保留 index）；rows 为全部 kept staff 行（cell-major、行自上而下，T16）；
// failures 为目标行 stage=staff 的失败项；row_failures 为非目标行 stage=staff_row 的失败
// （不阻断目标）；cell_ms 只记真正读图的格（按格序，含该格所有行读取耗时）。
struct StaffReadResult {
    std::vector<StaffSymbols> symbols;
    std::vector<StaffRowSymbols> rows;
    std::vector<CellFailure> failures;
    std::vector<CellFailure> row_failures;
    std::vector<double> cell_ms;
};

// T17：全部 kept staff 行的 staff-only 内容：symbols=row-local（T16 契约）+ rests=crop.image
// 帧（不合并）+ 行元数据。rows 为 cell-major（每 cell 行自上而下）；multi-rest 格保留空占位
// （不读图）；target row 也在 rows 中（目标 TAB 链仍以 read_staff_cells/read_measure_cells
// 为准）；failures 记逐行失败（stage=staff_row/rest_row），不阻断其它行；legacy rows 空 →
// rows 空（无其它 kept 轨，目标链不变）。不产出 Beat/StaffMeasure：时值/tie/写谱音高由
// assemble（T18B）单源构建；read_measure_rows 不读 TAB（其它轨 staff-only）。
struct StaffRowsReadResult {
    std::vector<StaffRowSymbols> rows;
    std::vector<CellFailure> failures;
};

// A12-2 阶段编排：入参 meta + window（窗口几何 + 本窗口像素）+ cell inputs；层内投影
// MeasureInput/MeasureNeighbor 后只把值类型传给 reader 与 complete_cross_measure_connectors。
// 多小节休止跳过；逐格失败记 failures 并追加 staff_symbols_failed warning；多行按 row.target
// 选目标，非目标行独立读并记 rows/row_failures（不合并、不阻断目标）；最后只给目标行补
// 跨小节 tie/slur（其它行 T17）。结果按窗口序、全局 index（调用方按窗口拼接）；inputs 为空=
// 全部单小节，非空须与 window.measures 同长；Error 表示长度不匹配或目标行缺失/歧义/track 不一致。
Result<StaffReadResult> read_staff_cells(const skeleton::ScoreMeta& meta,
                                         const skeleton::MeasureCropWindow& window,
                                         std::span<const MeasureCellInput> inputs = {},
                                         const StaffSymbolOptions& options = {});

// T17 阶段读入：入参 meta + window；逐 kept staff 行读 symbols+rests（staff-only/无 TAB；
// 不合并；目标链不受影响）。目标选择仍校验 row.target/meta.target_track（多 staff 0/>1
// target、track 不一致报错）；inputs 同其他阶段：为空=全部单小节/time=0；多小节休止/真实拍号
// 须由调用方（T18B/T19B）传入。非目标行跨小节 tie/slur 由本入口补齐（按 track+staff 跨格
// 匹配）；目标行以 T16 目标链为准。rows 为 cell-major 窗口序、全局 index（调用方按窗口拼接）。
Result<StaffRowsReadResult> read_measure_rows(const skeleton::ScoreMeta& meta,
                                              const skeleton::MeasureCropWindow& window,
                                              std::span<const MeasureCellInput> inputs = {},
                                              const StaffSymbolOptions& staff_options = {},
                                              const RestOptions& rest_options = {});

// 序列化：measure.json 带 schema_version=2；字段稳定、可排序、同输入两跑逐字节一致。
// 聚合版从 cells 中只取 measure 子结果、按各自 index 稳定排序后按旧键 "measures" 写出，
// 因此 cells 内部布局变化不影响 JSON 字节。仅当存在整格/子步骤失败时额外写
// "cell_failures"（A2），无失败时字节与旧版一致。
// 单格版只返回该格对象（无 schema_version），供测试/嵌套使用。
common::Json to_json(const MeasureData& data);
common::Json to_json(const MeasureResult& result);
common::Json to_json(const RestData& data);
// 聚合的 rests.json（schema_version=1）：从 cells 取 rests 子结果按旧键 "rests" 重组，只含
// RestData。
common::Json to_json_rests(const MeasureResult& result);
// 单格 staff 符号（无 schema_version，供测试/嵌套使用）与聚合的 staff.json。
common::Json to_json(const StaffSymbols& symbols);
common::Json to_json_staff(const std::vector<StaffSymbols>& symbols);

// 中间导出：<dir>/measure.json。
common::Result<void> dump(const MeasureResult& result, const common::DumpOptions& options);

// staff 符号导出：<dir>/staff.json（schema_version=5）与 <dir>/head_decision_trace.json
// （schema_version=2，B6 head 决策 trace；旧 staff.json 字段/字节不变）。
// 只读，不参与判定；staff.json 不含 timings/counts（每次运行都会变，逐字节比对会失效），
// 那些走 staff.done 事件。
common::Result<void> dump_staff(const std::vector<StaffSymbols>& symbols,
                                const common::DumpOptions& options);

// 休止导出：<dir>/rests.json + <dir>/annotations.rests.json + <dir>/rest_decision_trace.json
// （schema_version=2，B6 rest 决策 trace；旧 rests.json 字段/字节不变）。
// 两者都从 cells 里取 rests 子结果重组成旧 JSON（rests.json 按 index 排序，
// annotations 保持 cells 顺序），variant 只写进 annotations（structure_only / with_templates），
// 不参与评分。
common::Result<void> dump_rests(const MeasureResult& result, const common::DumpOptions& options,
                                std::string_view variant = "structure_only");

// 残差审计序列化：单格对象（无 schema_version）与聚合 audit.json（schema_version=1，按 index
// 稳定排序）；不再输出 candidates/site_*/attachment_*/clipped_rate/by_label/suppressed_by。
common::Json to_json(const CoverageAudit& audit);
common::Json to_json_audits(const MeasureResult& result);

// 残差审计导出：<dir>/audit.json。只读，不参与任何判定。
common::Result<void> dump_audits(const MeasureResult& result, const common::DumpOptions& options);

} // namespace aiaomr::measure
