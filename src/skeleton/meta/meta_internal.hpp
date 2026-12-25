#pragma once

// meta 子模块内部共享（非 public）：header 字形候选、分阶段 helper、拍号字形读取。
// 由 meta.cpp（系统 header 流程）、meta_shared.cpp（候选/起点/谱号/切线）、
// signature_helpers.cpp（调号链/拍号/调号）、timesig_events.cpp（拍号事件）共用。

#include <array>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "../internal/image.hpp"
#include "../system/common.hpp"

namespace aiaomr::skeleton::detail {

int header_window_px(const Gray& gray, int x_left, double deg,
                     const SkeletonThresholds& thresholds);

// T20：逐行谱线间距（deg）。首 staff 行沿用 purify 的 system deg（单 staff 系统与旧行为
// 逐位一致）；其余 staff 行按自身谱线间距中位数（与 purify::system_deg 同口径，0.1deg 取整）：
// 多 staff 系统里 treble/bass 行距可不同（p12 system2: 16 vs 20），旧统一 deg 会让后续行
// 谱号宽/高几何超门。<=0 时回退 fallback。
double row_median_deg(const std::vector<float>& lines, double fallback);

// 谱带内每一列（去掉谱线行后）的墨迹列段；header 字形按列段切分。
struct HeaderItem {
    ColumnRun run;
    int abs_x0{0};
    int abs_x1{0};
    bool split{false}; // 谱表中线上方、下方都有墨 → 拍号候选特征
    int glyph_top{-1}; // 忽略线带几何行后的字形纵向范围（拍号几何/模板用，旧整行擦口径）
    int glyph_bottom{-1};
};

// 单个 staff 行的 header 检测结果：谱号+调号（该行自身）与拍号（独立识别）。
struct BandHeader {
    Clef clef{Clef::kUnknown};
    bool clef_explicit{false};
    int key_fifths{0};
    // 只能从调号升降号个数读 fifths；关系大小调无法据此区分，不猜 minor，恒按默认大调输出。
    bool key_major{true};
    bool key_explicit{false};
    int clef_key_right{0};
    int beats{0};
    int beat_type{0};
    bool time_explicit{false};
    int time_right{0};
    int header_right{0};
    int header_string_right{0};
    common::Rect clef_box;
    common::Rect key_box;
    common::Rect time_box;
    std::vector<SkeletonWarning> warnings;
};

// T21：调号/换调字形类别（♯/♭/♮）与分类结果。T01 原型（sharp 1 / flat 2 / natural 2）+
// T02 binary F1（1px 容差）；观测取擦线后的 InkBand 紧框，模板在谱线行上的墨迹清零
// （谱线 mask 由 band.erased 逐像素复用实际擦除的纯线像素）。accepted 由调用方按
// thresholds.header.key_match_accept / key_match_min_margin 判定。
enum class KeyGlyphKind { kSharp, kFlat, kNatural };

struct KeyGlyphMatch {
    KeyGlyphKind kind{KeyGlyphKind::kFlat};
    int prototype{-1};
    double score{0.0};
    double second_score{0.0};
    double margin{0.0};
    bool accepted{false};
};

KeyGlyphMatch classify_key_glyph(const InkBand& band, const std::vector<float>& lines,
                                 const HeaderItem& item, double deg,
                                 const SkeletonThresholds& thresholds);

// 调号序列 → fifths：♯ 使 fifths +1，♭ 使 −1；♮ 抵消一个已有升降号（当前为 0 时是换调开头
// 取消旧调号，忽略）；同序列混合 ♯/♭、或 |fifths| 超 key_max_accidentals → uncertain。
// 空序列 explicit_ok=false（未读到调号）；仅 ♮（fifths=0）或 ♮ 后跟新号 → explicit_ok=true。
struct KeySequenceResult {
    bool explicit_ok{false};
    bool uncertain{false};
    int fifths{0};
};

KeySequenceResult resolve_key_sequence(std::span<const KeyGlyphKind> kinds,
                                       const SkeletonThresholds& thresholds);

// CP5-B：真实页标准调号线位（bbox 中心相对谱表顶线的 deg；bass ♯中心≈音位、♭中心=音位−0.52、
// ♮中心=音位；treble 同理）。ordinal 0..6 为升降号序位。
double key_bbox_slot_deg(Clef clef, KeyGlyphKind kind, int ordinal);
double key_natural_slot_deg(Clef clef, bool cancel_flat, int ordinal);
bool key_glyph_position_ok(Clef clef, const std::vector<float>& lines, double deg,
                           int band_origin_y, KeyGlyphKind kind, int ordinal,
                           const HeaderItem& item, const SkeletonThresholds& thresholds);
// CP5-B：字形右侧紧贴同 y 符头（实心/空心/连符干梁经谱线擦除后 head 组件仍独立）；命中→
// 该字形是音符临时号，不是调号。gap≤key_head_gap_max_deg，head-like 范围见 Header 注释。
// 直接在页面上另取右向 ROI（header band 右缘可能在临时号后/符头前截断：go_go m149 band
// 到 x436 而符头在 x450..485 → band 内看不到符头）。item_center_y 为字形中心的页面 y。
bool accidental_has_tight_head(const Gray& gray, double cut, const std::vector<float>& lines,
                               const HeaderItem& item, double item_center_y, double deg,
                               const SkeletonThresholds& thresholds);
// CP5-B：粘连 ♯ 簇（宽≥key_cluster_min_width_deg 的宽块）按竖向墨程≥stem_min_span 的列
// 找双竖笔，成对中心匹配标准 ♯ 音位；成功返回 pairs（= +fifths）与簇框，否则 nullopt。
struct KeyClusterMatch {
    int pairs{0};
    common::Rect box;
};
std::optional<KeyClusterMatch> decompose_sharp_cluster(const InkBand& band,
                                                       const std::vector<float>& lines,
                                                       const HeaderItem& item, Clef clef,
                                                       double deg,
                                                       const SkeletonThresholds& thresholds);

// 谱号右侧 header 字形链：调号字形类别（已过模板门）、调号右缘与拍号项下标。
struct BandKeyChain {
    std::vector<KeyGlyphKind> kinds;
    int key_right{-1};
    int timesig_index{-1};
    // CP5-B：key 区出现无法判定的候选（模板未过但似竖笔 / 宽 key 簇分解失败）→ 不适用
    // 「无 key 候选即已知 C」；被位置/紧贴门剔除的临时号/休止等正文不算候选。
    bool uncertain_candidate{false};
};

// 系统 header 检测的分阶段 helper（meta_shared.cpp / signature_helpers.cpp）。
int find_clef_index(const InkBand& band, const std::vector<HeaderItem>& items, double deg,
                    const SkeletonThresholds& thresholds, common::Rect& clef_component_box);
void resolve_band_clef(const Gray& gray, double cut, const std::vector<float>& lines,
                       double staff_top, double staff_bottom, double deg,
                       const SkeletonThresholds& thresholds, const InkBand& band,
                       const std::vector<HeaderItem>& items, int clef_index,
                       const common::Rect& clef_component_box, BandHeader& result);

// T20 高谱号带 gClef 候选（页面坐标框 + 2 类 × 2 原型的 soft NCC 评分，无阈值）：
// gClef 高约 7.2deg，标准 header band（staff ±0.7deg）会截断它；高谱号带围绕行谱表中线，
// 只收宽/高几何落在谱号带内的最左列 run。谱线行用 mask 从 ZNCC 里排除（T01 原型无谱线）。
struct ClefCandidate {
    common::Rect box;
    std::array<double, 2> kind_scores{}; // [0]=treble [1]=bass：同类全原型 max soft NCC
    std::array<int, 2> kind_prototypes{{-1, -1}};
    int top_kind{-1}; // 0=treble 1=bass；-1=无可用原型
    int prototype{-1};
    double score{0.0};
    double second_score{0.0};
    double margin{0.0};
};
std::optional<ClefCandidate> detect_clef_in_high_band(const Gray& gray, double cut, int x0, int x1,
                                                      const std::vector<float>& lines, double deg,
                                                      const SkeletonThresholds& thresholds);
// Treble 接受门：top=treble 且 score/margin 过 thresholds.header.clef_match_min_*。
bool clef_match_is_treble(const ClefCandidate& candidate, const SkeletonThresholds& thresholds);

// clef_right>0 时覆盖链起点（T20 高谱号带 treble / 深擦线 F 回退：谱号框右缘可能晚于
// 标准带 item 右缘，例如 F 谱号圆点在 body run 之外）；0=沿用 item.abs_x1（旧 bass 行为）。
int header_chain_end(const std::vector<HeaderItem>& items, const InkBand& band, int clef_index,
                     int clef_right, double staff_top, double staff_bottom, double deg,
                     const SkeletonThresholds& thresholds);
BandKeyChain scan_band_key_chain(const Gray& gray, double cut, const InkBand& band,
                                 const std::vector<HeaderItem>& items, int clef_index,
                                 int chain_end, const std::vector<float>& lines, double deg,
                                 const SkeletonThresholds& thresholds, BandHeader& result);
int resolve_band_time_right(const Gray& gray, double cut, const std::vector<float>& lines,
                            double staff_top, double staff_bottom, double deg,
                            const SkeletonThresholds& thresholds, const InkBand& band,
                            const std::vector<HeaderItem>& items, int clef_index, int timesig_index,
                            int staff_middle_y, BandHeader& result);
void resolve_band_key(const std::vector<KeyGlyphKind>& kinds, const SkeletonThresholds& thresholds,
                      BandHeader& result);
void resolve_band_header_right(const Gray& gray, double deg, const SkeletonThresholds& thresholds,
                               const std::vector<HeaderItem>& items, int clef_index, int key_right,
                               int timesig_right, bool extend_with_fallback, int fallback_right,
                               BandHeader& result);

int staff_left_edge(const Gray& gray, double cut, const std::vector<float>& staff_lines,
                    int min_run_px);
int fallback_header_right(const Gray& gray, double cut, int x_left, double staff_top,
                          double staff_bottom, double deg, const std::vector<float>& staff_lines,
                          const SkeletonThresholds& thresholds, bool loose_start,
                          double band_pad_deg, double window_deg);
std::vector<HeaderItem> header_items(const InkBand& band, int staff_middle_y);
std::optional<GlyphCanvas> digit_canvas(const InkBand& band, int x0, int x1, int y0, int y1);

bool is_timesig_geometry(const HeaderItem& item, double deg, const SkeletonThresholds& thresholds,
                         bool allow_wide = false);

// 拍号字形：上下两半分别读数字（支持多位数）；两边都过阈值且分母合理才算读到。
struct TimesigGlyph {
    bool digits_ok{false};
    int beats{0};
    int beat_type{0};
    double confidence{0.0};
};
TimesigGlyph read_timesig_glyph(const InkBand& band, const HeaderItem& item, int staff_middle_y,
                                double deg, const SkeletonThresholds& thresholds,
                                int split_abs_y = -1);

// --- 签名字形几何 helper（signature_helpers.cpp） ---
common::Rect item_page_box(const InkBand& band, const HeaderItem& item);

struct ClefDotScan {
    int count{0};
    int right{0}; // 最右圆点的页面 x；0=没有
};
ClefDotScan scan_clef_dots(const Gray& gray, double cut, int clef_right, double staff_top,
                           double staff_bottom, const std::vector<float>& lines, double deg,
                           const SkeletonThresholds& thresholds);

// 粘连成一段宽字形的调号簇：按连通域/竖笔拆出，只给裁切与复核，fifths=0 表示不硬猜。
std::optional<SignatureGlyph> key_cluster_glyph(const InkBand& band, const HeaderItem& item,
                                                const std::vector<float>& lines, double deg,
                                                const SkeletonThresholds& thresholds,
                                                int row_index);
std::optional<SignatureGlyph> stroke_key_cluster(const InkBand& band, const HeaderItem& item,
                                                 double deg, const SkeletonThresholds& thresholds,
                                                 int row_index);

// V 视频帧拍号数字读不出时的结构兜底：两个上下叠、中心 x 重合的数字块（或合并成一的高块）。
std::optional<SignatureGlyph> time_signature_from_components(const InkBand& band,
                                                             const HeaderItem& item,
                                                             int staff_middle_y, double deg,
                                                             int row_index);

// 临时升降号 vs 调号：临时号右侧 4deg 内有同一线/间（中心 y 几乎相等）的符头。
bool accidental_has_following_notehead(const Gray& gray, double cut, const HeaderItem& item,
                                       const std::vector<float>& lines, double deg);

} // namespace aiaomr::skeleton::detail
