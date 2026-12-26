#pragma once

// MusicXML 写前规划/诊断（writers 内部头）：结构记号按 source_index 去重、模型不变量与
// warning/lossy 聚合；musicxml.cpp 只做 tie/slur 布局与 XML 序列化。与 assemble::validate_score
// 的故意差异见 musicxml_plan.cpp 顶部说明。

#include <cstddef>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"

namespace aiaomr::writers::detail {

// MusicXML divisions：四分音符 = 960 tick（与 assemble 的 kTicksPerQuarter
// 同值；层边界不共享内部头）。
inline constexpr int kDivisions = 960;

// 写出前收集的诊断：errors 非空 -> E_WRITE；strict 且 lossy 非空 -> E_WRITE 不落盘；
// 否则照常写出并填入 WriteResult（与 write_gp7 的 warnings/lossy 口径一致）。
struct Diagnostics {
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    std::vector<assemble::LossyReason> lossy_reasons;
    int incomplete_beats{0};
};

// 单个物理小节的结构记号（反复/小节线/ending 起止/导航），按 source_index 去重后使用。
struct MeasureMarks {
    bool repeat_open{false};
    int repeat_close{-1};
    assemble::BarlineStyle barline{assemble::BarlineStyle::kSingle};
    std::string ending_start;
    std::string ending_stop;
    std::vector<skeleton::NavigationMark> nav_start;
    std::vector<skeleton::NavigationMark> nav_end;
};

struct StructurePlan {
    std::vector<MeasureMarks> measures;
    int invalid_ending_bits{0};
    int invalid_repeat_close{0};
    int unrepresented_navigations{0};
    bool has_tempo{false};
    int tempo{0};
};

// 滑音布局：pair slide（shift/legato）在起点/终点各挂一个 number；单侧 in/out 各占一个 number。
// 配对规则与 assemble::apply_pair_slides 同口径：同弦（TAB）或同写谱音高（pitched-only）的下一个
// 普通音，中间不夹休止/空拍/同键音。
struct NoteSlideFlags {
    std::vector<int> starts;
    std::vector<int> stops;
};

using MeasureSlides = std::vector<std::vector<NoteSlideFlags>>; // [beat][note]
using PartSlides = std::vector<std::vector<MeasureSlides>>;     // [measure][staff][beat][note]

struct SlideLayout {
    PartSlides slides;
    int unmatched_pairs{0};   // pair 滑音找不到合法后继 -> lossy slide_unmatched
    int kind_merged{0};       // legato/shift 都写 <slide>（warning，不记 lossy）
    int direction_dropped{0}; // 单侧 in/out 的方向无法表达（warning，不记 lossy）
};

SlideLayout build_part_slides(const assemble::Track& track, std::size_t measure_count);

// tie 布局：按 (staff, voice) 追踪紧邻前拍，跨小节/跨 staff 互不串音；空小节/休止/空拍切断链。
struct NoteTieFlags {
    bool start{false};
    bool stop{false};
};

using MeasureTies = std::vector<std::vector<NoteTieFlags>>; // [beat][note]
using PartTies = std::vector<std::vector<MeasureTies>>;     // [measure][staff][beat][note]

struct TieLayout {
    PartTies ties;
    int unmatched{0}; // kTie 延续音找不到紧邻前拍同音高起点 -> lossy tie_unmatched
};

TieLayout build_part_ties(const assemble::Track& track, std::size_t measure_count);

std::string join(const std::vector<std::string>& items);
std::string join_codes(const std::vector<assemble::LossyReason>& reasons);

int duration_ticks(assemble::DurationValue value, bool dotted);
// 拍号 -> 小节 tick（与 assemble 的 measure_ticks 同式）；非法拍号按 1 兜底，不在此校验。
int bar_ticks(const assemble::Measure& measure);
bool slur_in_range(const assemble::SlurSpan& span, std::size_t beat_count);
int measure_source_key(const assemble::Measure& measure);

// 结构记号按显示格（source_index）去重：多小节休止展开出的同一 source_index 物理小节只在
// 首/末物理小节写 repeat_open / repeat_close / barline / ending 端点 / 导航，避免重复。
StructurePlan build_structure_plan(const assemble::ScoreDocument& document);

// 写出前校验/诊断：只覆盖 MusicXML 实际消费的内容。非法 slur 按 lossy 跳过（不阻断写出），
// 其余模型不变量错误（缺 written_pitch、normal 无音符、rest/empty 带音符等）fail loud。
Diagnostics collect_diagnostics(const assemble::ScoreDocument& document,
                                const std::vector<const assemble::Track*>& selected,
                                const StructurePlan& plan);

} // namespace aiaomr::writers::detail
