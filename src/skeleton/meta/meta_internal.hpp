#pragma once

// meta 子模块内部共享（非 public）：header 字形候选、拍号字形读取（TimesigGlyph /
// BandInkProfile / read_timesig_glyph / read_stacked_timesig）与分阶段 helper；
// 由 meta.cpp（系统 header 流程）、meta_shared.cpp（候选/起点/谱号/切线）、
// measure_signatures.cpp（小节签名字形）、timesig_events.cpp（拍号事件）共用。

#include <array>
#include <cstdint>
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
    int raw_top{-1}; // 忽略线带几何行后的全部墨行范围（含孤立抗锯齿行；谱号高度用）
    int raw_bottom{-1};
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
    int count{0};
    common::Rect box;
};
std::optional<KeyClusterMatch>
decompose_sharp_cluster(const InkBand& band, const std::vector<float>& lines,
                        const HeaderItem& item, Clef clef, double deg,
                        const SkeletonThresholds& thresholds, int first_ordinal = 0);
// 粘连 ♭ 簇：每枚一条竖笔，按标准 ♭ 音位（含低音谱表第五枚 G♭ 底线槽位）校验；
// 成功返回 count（= -fifths）与簇框，否则 nullopt。
std::optional<KeyClusterMatch> decompose_flat_cluster(const InkBand& band,
                                                      const std::vector<float>& lines,
                                                      const HeaderItem& item, Clef clef, double deg,
                                                      const SkeletonThresholds& thresholds,
                                                      int first_ordinal = 0);

// 拍号字形读取（原 stacked_digits.hpp）：从一条窄墨迹带读取上下叠放的拍号数字（分子/分母），
// 供 timesig_events.cpp 与 header/signature 的拍号读取共用。

// 拍号字形：上下两半分别读数字（支持多位数）；两边都过阈值且分母合理才算读到。
struct TimesigGlyph {
    bool digits_ok{false};
    int beats{0};
    int beat_type{0};
    double confidence{0.0};
};

// 一条墨迹带在给定列区间内的行/列墨迹投影：构造一次后可多次查询（半区几何、列 run、墨迹
// 包围盒、整行是否有墨），避免每试一个候选分割行都重扫整条带。每列一个行位图（64 行/字）。
class BandInkProfile {
  public:
    BandInkProfile(const InkBand& band, int x0, int x1, int y0, int y1);

    struct BBox {
        int left{0};
        int right{-1};
        int top{0};
        int bottom{-1};
        bool valid() const {
            return right >= left && bottom >= top;
        }
    };
    // 列区间 [x_begin, x_end]（含端点）× 行区间 [row_begin, row_end) 的墨迹紧包围盒。
    std::optional<BBox> ink_bbox(int x_begin, int x_end, int row_begin, int row_end) const;
    // 行区间 [row_begin, row_end) 内按“该列是否有墨”切出的连续列段（列间隙不合并）。
    std::vector<std::pair<int, int>> column_runs(int x_begin, int x_end, int row_begin,
                                                 int row_end) const;
    // 该行在投影列区间内是否有墨。
    bool row_has_ink(int row) const;
    // 该列在行区间 [row_begin, row_end) 内的墨迹像素数。
    int ink_count_in_rows(int x, int row_begin, int row_end) const;

  private:
    static const int kWordBits = 64;
    int x0_{0};
    int x1_{-1};
    int y0_{0};
    int rows_{0};
    int words_{0};
    std::vector<std::uint64_t> columns_;  // [x - x0_] * words_ + word
    std::vector<std::uint64_t> row_mask_; // words_：任一列在该行有墨
    bool column_has_ink_in_rows(int x, int row_begin, int row_end) const;
};

// split_abs_y >= 0 时按该页面 y 位置分割（系统内变更检测）；否则按 staff_middle_y 行中线。
TimesigGlyph read_timesig_glyph(const InkBand& band, const HeaderItem& item, int staff_middle_y,
                                double deg, const SkeletonThresholds& thresholds,
                                int split_abs_y = -1);

// 在 item.run 的 [top+1, bottom] 内枚举上下分割行并读拍号（band 局部坐标），返回置信度最高
// 且过 change_digit_accept 的合格字形；没有时返回 nullopt。评估顺序同逐行枚举（升序、严格 >
// 取首个），仅跳过与上一分割墨集完全相同的“空行分割”等价类（见 stacked_digits.cpp）。
std::optional<TimesigGlyph> read_stacked_timesig(const InkBand& band, const HeaderItem& item,
                                                 double deg, const SkeletonThresholds& thresholds);

// 系统 header 检测的分阶段 helper（meta_shared.cpp / meta.cpp）。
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
                     int clef_right, const std::vector<float>& lines, Clef clef, double deg,
                     const SkeletonThresholds& thresholds);
// header 拍号的结构证据：上下半片数字模板都过接受门（读得出拍数/拍值），而非只看宽/高几何。
bool header_timesig_readable(const InkBand& band, const HeaderItem& item,
                             const std::vector<float>& lines, double deg,
                             const SkeletonThresholds& thresholds);
void resolve_band_header_right(const Gray& gray, double deg, const SkeletonThresholds& thresholds,
                               const std::vector<HeaderItem>& items, int clef_index, int key_right,
                               int timesig_right, int fallback_right, BandHeader& result);

int staff_left_edge(const Gray& gray, double cut, const std::vector<float>& staff_lines,
                    int min_run_px);
int fallback_header_right(const Gray& gray, double cut, int x_left, double staff_top,
                          double staff_bottom, double deg, const std::vector<float>& staff_lines,
                          const SkeletonThresholds& thresholds, bool loose_start,
                          double band_pad_deg, double window_deg);
std::vector<HeaderItem> header_items(const InkBand& band, int staff_middle_y, double deg,
                                     int strict_from_x = -1, bool refine = true);
bool is_timesig_geometry(const HeaderItem& item, double deg, const SkeletonThresholds& thresholds,
                         bool allow_wide = false);

} // namespace aiaomr::skeleton::detail
