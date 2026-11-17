#pragma once

// measure 节奏几何（M3c）内部头：判据常量 + 各检测阶段共享的数据类型/函数声明。
// 判据来源：archive/aiaomr-python-v0/src/aiaomr/score/locate/staff/{head_scan,
// head_templates,stem_detect,beam_detect,beam_geometry,flags,rests,dots,ties}.py
// （只读参照，数值按"格"口径搬过来；本层不依赖旧实现）。视频尺度只做明显兜底，不承诺。
//
// 模块划分（每个检测阶段一个 TU，行为由 tests/unit/test_rhythm.cpp 覆盖）：
//   rhythm_staff.cpp  线位/搜索带/行墨迹/组件合并等公共几何
//   rhythm_rests.cpp  休止字形（含多小节休止条/矩形休止）
//   rhythm_stems.cpp  符干候选 + 符头附着/方向
//   rhythm_heads.cpp  符头候选（行跨度带 + 填充率/空心孔）
//   rhythm_beams.cpp  横梁候选 + 层数归属
//   rhythm_flags.cpp  符尾钩结构计数
//   rhythm_dots.cpp   附点候选 + 锚点归属
//   rhythm_ties.cpp   连音弧（tie 候选 / slur 证据）
//   rhythm.cpp        编排、事件合并、时值换算、状态判定、序列化

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "internal/rhythm_raster.hpp"
#include "rhythm.hpp"

namespace aiaomr::measure::detail::rhythm {

// ---- 搜索带 ----
// 符头搜索带：五线上下各 2.5 格（R-12）；符干带更大（R-15），下界让开 TAB 首线。
constexpr double kHeadBandPadDeg = 2.5;
constexpr double kStemBandPadDeg = 5.5;
constexpr double kStemBelowPadDeg = 3.5;
// 擦谱线行：线心上下各 0.08 格（至少 1 px）。
constexpr double kStaffLineErasePadDeg = 0.08;

// ---- 符头 ----
constexpr double kHeadWidthMinDeg = 0.55;
constexpr double kHeadWidthMaxDeg = 2.15;
constexpr double kHeadHeightMinDeg = 0.45;
constexpr double kHeadHeightMaxDeg = 1.65;
constexpr double kHeadRowSpanMinDeg = 0.50;
constexpr double kHeadRowSpanMaxDeg = 2.10;
constexpr double kHeadMinAreaDeg2 = 0.16;
constexpr double kHeadFragmentOverlapRatio = 0.55;
constexpr double kHeadFragmentGapDeg = 0.30;
constexpr double kHeadFillMin = 0.62;
constexpr double kHeadHoleFillMax = 0.30;
constexpr double kHeadHoleWindowRatio = 0.34;
constexpr double kHeadMinFill = 0.32;
constexpr double kHeadAspectMin = 1.02;
constexpr double kHeadAspectMax = 2.50;
// 空心按宽度分全音符/二分音符：全音符字形明显更宽（旧版 whole 1.60-1.72 格、minim 1.18-1.32）。
constexpr double kHeadWholeWidthDeg = 1.42;
constexpr double kHeadWholeChordDxDeg = 0.35;
// 自适应字号：同一裁片内符头尺寸一致；离中位宽高过远的候选是休止/印刷数字/横梁碎片。
constexpr double kHeadSizeMinRatio = 0.72;
constexpr double kHeadWidthMinRatio = 0.70;
constexpr int kHeadAdaptiveMinCount = 3;
// 符头中心到符干的横向偏移（恢复被裁片切掉的符头时按此估计）。
constexpr double kStemHeadOffsetDeg = 0.40;

// ---- 符干 ----
constexpr double kStemThicknessMinDeg = 0.07;
constexpr double kStemThicknessMaxDeg = 0.32;
constexpr double kStemLengthMinDeg = 1.15;
constexpr double kStemLengthMaxDeg = 6.00;
constexpr double kStemHeadedMaxLengthDeg = 12.0;
constexpr double kStemGapDeg = 0.10;
constexpr double kStemColumnMergeDeg = 0.08;
constexpr double kStemSlopeMax = 0.18;
constexpr double kStemAttachDxDeg = 0.90;
constexpr double kStemAttachDyDeg = 0.75;
constexpr double kStemTrimWidthRatio = 2.5;
constexpr double kStemEdgeClipDeg = 0.50;
constexpr double kBarlineLengthRatio = 0.90;
constexpr double kBarlineEdgeDeg = 1.00;

// ---- 横梁 ----
constexpr double kBeamStemEraseDeg = 0.12;
constexpr double kBeamMinWidthDeg = 0.55;
constexpr double kBeamMinThicknessDeg = 0.10;
constexpr double kBeamMaxThicknessDeg = 0.50;
// 长斜梁（低音谱大跳）bbox 很高，不能按高度筛；按中心线斜率上限筛（约 45-50°）。
constexpr double kBeamMaxSlope = 1.00;
constexpr double kBeamMinAspectRatio = 2.0;
constexpr double kBeamAttachTolDeg = 0.40;
constexpr double kBeamBandDeg = 2.20;
constexpr double kBeamLayerSepDeg = 0.20;
constexpr double kBeamOutsidePadDeg = 0.50;
constexpr int kBeamMaxLayers = 3;

// ---- 符尾钩 ----
constexpr double kFlagWindowDeg = 1.40;
constexpr double kFlagDyDeg = 1.80;
constexpr double kFlagStemMarginDeg = 0.30;
constexpr double kFlagSideRatio = 0.90;
constexpr double kFlagMinAreaDeg2 = 0.06;
constexpr double kFlagMinHeightDeg = 0.50;
constexpr double kFlagMinWidthDeg = 0.15;
constexpr double kFlagRowMergeDeg = 0.15;
constexpr double kFlagHookMinRunDeg = 0.056;
constexpr double kFlagHookMinSupportDeg = 0.085;
constexpr double kFlagFlattenRatio = 0.85;
constexpr int kFlagMaxHooks = 3;

// ---- 休止 ----
constexpr double kRestInsidePadDeg = 0.30;
constexpr double kRestHeightMinDeg = 1.00;
constexpr double kRestHeightMaxDeg = 3.60;
constexpr double kRestWidthMinDeg = 0.35;
constexpr double kRestWidthMaxDeg = 1.70;
constexpr double kRestMinAreaDeg2 = 0.02;
constexpr double kRestFragmentOverlapRatio = 0.45;
constexpr double kRestFragmentGapDeg = 0.60;
constexpr double kRestRectWidthMinDeg = 0.80;
constexpr double kRestRectWidthMaxDeg = 1.70;
constexpr double kRestRectHeightMinDeg = 0.15;
constexpr double kRestRectHeightMaxDeg = 0.65;
constexpr double kRestRectFillMin = 0.80;
constexpr double kRestRectAspectMin = 1.70;
constexpr double kRestLineSnapDeg = 0.30;
constexpr double kRestSquiggleHeightMinDeg = 2.00;
constexpr double kRestQuarterAspectMin = 1.30;
constexpr double kRestHookProtrudeDeg = 0.30;
constexpr int kRestHookRowGapPx = 2;
constexpr double kRestUnknownMinWidthDeg = 0.60;
constexpr double kRestBarWidthRatio = 0.50;
constexpr double kRestBarHeightMaxDeg = 2.50;
constexpr double kRestVerticalStrokeFillMin = 0.80;
constexpr int kRestVerticalStrokeMinColumns = 3;
constexpr double kRestVerticalStrokeBridgeDeg = 0.60;

// ---- 附点 ----
constexpr double kDotMinAreaDeg2 = 0.004;
constexpr double kDotMaxAreaDeg2 = 0.30;
constexpr double kDotMinSideDeg = 0.22;
constexpr double kDotMaxSideDeg = 0.52;
constexpr double kDotAspectMin = 0.50;
constexpr double kDotAspectMax = 2.00;
constexpr double kDotFillMin = 0.50;
constexpr double kDotDxMinDeg = 0.10;
constexpr double kDotDxMaxDeg = 1.35;
constexpr double kDotDyDeg = 0.55;
constexpr double kDotClearDeg = 0.04;
constexpr double kDotRestDyPadDeg = 0.10;

// ---- 连音弧（tie/slur）----
constexpr double kTieDyDeg = 0.30;
constexpr double kTieMinGapDeg = 0.80;
constexpr double kTieMaxGapDeg = 12.0;
constexpr double kTieCurvatureMinDeg = 0.15;
constexpr double kTieCurvatureMaxDeg = 1.00;
constexpr double kTieCurvatureStepDeg = 0.05;
constexpr double kTieBaseOffsetMinDeg = 0.20;
constexpr double kTieBaseOffsetMaxDeg = 0.70;
constexpr double kTieBaseOffsetStepDeg = 0.10;
constexpr double kTieSamples = 30.0;
constexpr double kTieWindowDeg = 0.10;
constexpr double kTieMinHit = 0.65;
constexpr double kSlurMaxDyDeg = 3.00;
constexpr double kSlurMinHit = 0.55;

// ---- 不支持的记谱（返回 kUnsupported，不硬读）----
constexpr double kMultiVoiceDxDeg = 0.35;
constexpr double kGraceSlashMinLengthDeg = 0.45;
constexpr double kGraceSlashMaxLengthDeg = 1.60;
constexpr double kGraceSlashMaxThicknessDeg = 0.14;
constexpr double kGraceSlashAngleMinDeg = 30.0;
constexpr double kGraceSlashAngleMaxDeg = 75.0;

// ---- 时值 ----
constexpr int kDottedRatioNum = 3;
constexpr int kDottedRatioDen = 2;

}  // namespace aiaomr::measure::detail::rhythm

namespace aiaomr::measure::detail {

using common::Rect;

// 小工具：deg 单位换算成像素（至少 1 px，保证低 deg 不退化）。
inline int round_to_int(double value) {
    return static_cast<int>(std::lround(value));
}

inline int px_of(double deg_value, double deg) {
    return std::max(1, round_to_int(deg_value * deg));
}

inline double rect_center_x(const Rect& rect) {
    return static_cast<double>(rect.x) + static_cast<double>(rect.width) / 2.0;
}

inline double rect_center_y(const Rect& rect) {
    return static_cast<double>(rect.y) + static_cast<double>(rect.height) / 2.0;
}

inline int rect_center_x_px(const Rect& rect) {
    return rect.x + rect.width / 2;
}

inline int rect_center_y_px(const Rect& rect) {
    return rect.y + rect.height / 2;
}

inline bool rects_intersect(const Rect& first, const Rect& second) {
    return first.x < second.x1() && second.x < first.x1() && first.y < second.y1() &&
           second.y < first.y1();
}

inline Rect rect_expand(const Rect& rect, int margin) {
    return Rect{rect.x - margin, rect.y - margin, rect.width + 2 * margin,
                rect.height + 2 * margin};
}

// 裁片几何：五线位/搜索带/TAB 保护。rhythm_staff.cpp
struct StaffContext {
    double deg{0.0};
    int width{0};
    int height{0};
    int ticks_per_beat{0};
    int bar_ticks{0};
    std::vector<double> lines;   // 五条谱线的裁片相对 y（升序）
    rhythm::Band head_band;      // 符头/休止候选搜索带
    rhythm::Band stem_band;      // 符干/横梁搜索带
    rhythm::Band rest_band;      // 休止字形搜索带
};

StaffContext make_staff_context(const common::Image& image,
                                const std::vector<float>& staff_lines, float deg,
                                const MeasureContext& context, const ReadOptions& options);

// 某一行在 [search_left, search_right] 附近的连续墨迹左右边界（闭区间）。
bool row_ink_span_in(const rhythm::BinaryImage& binary, int y, int search_left, int search_right,
                     int& left, int& right);

// 某一行在 center 附近的连续墨迹左右边界/宽度（符干裁剪用）。
bool row_ink_span(const rhythm::BinaryImage& binary, int y, int center_column, int& left,
                  int& right);
int contiguous_ink_width(const rhythm::BinaryImage& binary, int y, int center_column);

// 该行是否落在被擦掉的谱线行上（碎片合并/纵向桥接时用）。
bool row_is_staff_line(int y, const StaffContext& staff);

// 组件合并（被谱线切开的同一字形）。
rhythm::Component merge_components(const rhythm::Component& first,
                                   const rhythm::Component& second);
// max_width/max_height > 0 时只合并合并后 bbox 不超限的碎片（避免把横梁/附点并进符头）。
std::vector<rhythm::Component> merge_fragments(std::vector<rhythm::Component> components,
                                               double overlap_ratio, int gap_px,
                                               int max_width = 0, int max_height = 0);
double component_fill_in_box(const rhythm::Component& component, const Rect& box,
                             const StaffContext& staff);
double center_ink_fraction(const rhythm::Component& component, const Rect& box, double ratio,
                           const StaffContext& staff);

// ---- 各检测阶段（每个阶段一个 TU）----

struct RestCandidate;
struct HeadCandidate;
struct StemCandidate;
struct BeamSegment;
struct DotCandidate;

// rhythm_rests.cpp
enum class RestKind {
    kWhole,
    kHalf,
    kQuarter,
    kEighth,
    kSixteenth,
    kThirtySecond,
    kBar,
    kUnknown,
};

struct RestCandidate {
    Rect box;
    RestKind kind{RestKind::kUnknown};
    double confidence{0.0};
    // true = 只按通用尺寸/钩数判出来的候选（八分/十六分/unknown）。这类字形与空心符头
    // 几何相近，要与符头候选交叉裁决；矩形休止/多小节休止条按贴线判据是确定性的。
    bool ambiguous{false};
};

std::vector<RestCandidate> detect_rests(const rhythm::BinaryImage& no_lines,
                                        const StaffContext& staff);
int rest_duration_ticks(RestKind kind, int ticks_per_beat, int bar_ticks);

// rhythm_stems.cpp
struct StemCandidate {
    double x{0.0};
    int top{0};            // 裁剪后行程（判长度/附着/附着点）
    int bottom{0};
    int raw_top{0};        // 可见行程（横梁/符尾窗口要用墨迹真正连到哪）
    int raw_bottom{0};
    int thickness{1};      // 中位行宽（px）
    bool direction_up{false};
    bool direction_known{false};
    int beam_layers{0};
    bool beamed{false};
    int flag_hooks{-1};    // -1 未判、0 无符尾、>=1 钩数
    Rect flag_box;
    double flag_confidence{0.0};
    std::vector<int> heads;
};

std::vector<StemCandidate> detect_stems(const rhythm::BinaryImage& no_lines,
                                        const StaffContext& staff);

// rhythm_heads.cpp
struct HeadCandidate {
    Rect box;
    bool filled{false};
    double confidence{0.0};
    int stem{-1};
};

// 符头候选（不含 rest 屏蔽；与 rests 的交叉裁决在 rhythm.cpp 编排里做）。
std::vector<HeadCandidate> detect_heads(const rhythm::BinaryImage& no_lines,
                                        const StaffContext& staff);

// 符头 ↔ 符干附着 + 符干方向（rhythm_stems.cpp；用 head.stem 回填）。
void attach_heads(std::vector<HeadCandidate>& heads, std::vector<StemCandidate>& stems,
                  const StaffContext& staff);

// rhythm_beams.cpp
struct BeamSegment {
    Rect box;
    std::vector<std::pair<int, double>> columns;   // (x, 该列墨迹中心 y)
    double center_at(double x) const;
};

std::vector<BeamSegment> detect_beams(const rhythm::BinaryImage& no_lines,
                                      const StaffContext& staff,
                                      const std::vector<StemCandidate>& stems);
void assign_beam_layers(std::vector<StemCandidate>& stems,
                        const std::vector<BeamSegment>& beams, const StaffContext& staff);

// rhythm_flags.cpp
void detect_flags(const rhythm::BinaryImage& no_lines, const StaffContext& staff,
                  std::vector<StemCandidate>& stems);

// rhythm_dots.cpp
struct DotCandidate {
    Rect box;
    int anchor_head{-1};
    int anchor_rest{-1};
};

std::vector<DotCandidate> detect_dots(const rhythm::BinaryImage& no_lines,
                                      const StaffContext& staff,
                                      const std::vector<HeadCandidate>& heads,
                                      const std::vector<RestCandidate>& rests,
                                      const std::vector<StemCandidate>& stems,
                                      const std::vector<BeamSegment>& beams);

// rhythm_ties.cpp
struct TieCandidate {
    int first_head{-1};
    int second_head{-1};
    double score{0.0};
};

// 连音弧：同高相邻符头 = tie 候选；不同高 = slur 证据（写进 evidence）。
std::vector<TieCandidate> detect_tie_candidates(const rhythm::BinaryImage& no_lines,
                                                const StaffContext& staff,
                                                const std::vector<HeadCandidate>& heads,
                                                std::vector<Evidence>& evidence);

// rhythm_report.cpp：几何证据整理（head/stem/beam/flag/rest/dot + tie/slur）。
void append_evidence(RhythmReport& report, const std::vector<HeadCandidate>& heads,
                     const std::vector<RestCandidate>& rests,
                     const std::vector<StemCandidate>& stems,
                     const std::vector<BeamSegment>& beams,
                     const std::vector<DotCandidate>& dots, std::vector<Evidence> extra);

// rhythm_assemble.cpp：几何候选 -> 事件/RhythmReport（含状态判定）。
RhythmReport assemble_rhythm(const StaffContext& staff, const std::vector<HeadCandidate>& heads,
                             const std::vector<RestCandidate>& rests,
                             const std::vector<StemCandidate>& stems,
                             const std::vector<BeamSegment>& beams,
                             const std::vector<DotCandidate>& dots,
                             const std::vector<TieCandidate>& ties,
                             std::vector<Evidence> slur_evidence, bool multi_voice, bool grace);

}  // namespace aiaomr::measure::detail
