#pragma once

// writers/score_doc 内部：staff 节奏事件（时值/休止/tie/音高）的中间表示与推导。
// 只在 score_doc 内使用。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "staff_pitch.hpp"

namespace aiaomr::writers::detail {

int duration_ticks(DurationValue value, bool dotted);
double tab_column_page_x(const skeleton::MeasureCrop& crop, double x_ratio);

// 有效拍号：measure 层拍号（MeasureData.time）优先，其次 skeleton meta 传播，缺省 4/4 并标
// defaulted。assemble 写小节拍号与 rhythm 算 bar_ticks/整小节休止共用同一结果，禁止再读
// MeasureCrop.time_*（那是 dump/review 视图，不是 measure 层输入契约）。
struct EffectiveTimeSignature {
    int beats{4};
    int beat_type{4};
    bool defaulted{false};
};

EffectiveTimeSignature effective_time_signature(const skeleton::ScoreMeta& meta,
                                                const measure::MeasureData* data,
                                                int display_index);

// 有效拍号对应小节 tick 数；拍号无法用整数 tick 表达时退回已声明的 4/4 默认。
int bar_ticks_for_time(const EffectiveTimeSignature& time);

struct RhythmEvent {
    double x{0.0};
    bool rest{false};
    DurationValue duration{DurationValue::kQuarter};
    bool dotted{false};
    bool tie_in{false};       // 兼容：任一头有 tie 弧；精确到弦用 tie_in_heads/note.tied
    std::vector<int> heads;   // staff noteheads（和弦），rest 时为空
    std::vector<int> pitches; // 每个 head 的发声音高（MIDI）；-1=判不出，与 heads 等长
    // 有 tie 弧连入的 head 在 heads 中的下标（升序）：和弦里只延续被连的符头。
    std::vector<int> tie_in_heads;
    bool duration_known{true};
};

struct PlacedBeat {
    int tick{0};
    int ticks{0};
    double x{0.0};
    Beat beat;
};

// TAB 列 x（页面坐标）与 staff 事件保序对齐结果；未命中列按 x 与事件交错补写。
struct ColumnAlignment {
    std::vector<double> x;
    std::vector<std::vector<int>> columns_of_event;
    std::vector<int> unmatched;
};

// build_cell_rhythm 落拍阶段的共享状态：主流程/helper 一起推进 tick、计数与诊断。
struct CellRhythmState {
    const skeleton::MeasureCrop& crop;
    const std::vector<measure::TabColumn>& columns;
    const std::vector<double>& column_x;
    const std::vector<RhythmEvent>& events;
    const std::vector<std::vector<int>>& columns_of_event;
    const std::vector<int>& unmatched_columns;
    const PitchContext& pitch_context;
    std::vector<writers::Note>& previous_notes;
    MeasureAlignment& diagnostic;
    std::vector<PlacedBeat>& placed;
    std::vector<uint8_t>& orphan_written;
    int tick{0};
    int tie_dropped{0};
    int staff_pitch_notes{0};
    int orphans_written{0};
    int defaulted_durations{0};
};

// cell 落拍 helper（rhythm_events.cpp / rhythm_align.cpp / rhythm.cpp）：
ColumnAlignment align_events_to_columns(const skeleton::MeasureCrop& crop,
                                        const std::vector<measure::TabColumn>& columns,
                                        const std::vector<RhythmEvent>& events, double tolerance);
// 无 TAB 列的事件：按谱面音高换算弦品；tie 前驱不足时降普通音并计数。
void fill_staff_pitch_beat(const RhythmEvent& event, const PitchContext& pitch_context,
                           const std::vector<writers::Note>& previous_notes, Beat& beat,
                           int& staff_pitch_notes, int& tie_dropped);
// 有 TAB 列的事件：逐音判定 tie，并写 matched 对齐诊断。
void fill_tab_beat(const RhythmEvent& event, int event_index, int tick, Beat& beat,
                   const std::vector<int>& event_columns, CellRhythmState& state);
// 孤儿 TAB 列：默认四分、保序补写（保留 tie 合法前驱判定）。
void emit_orphan_beat(int column_index, double x, CellRhythmState& state);
bool orphan_over_rest(int column_index, const std::vector<double>& column_x,
                      const std::vector<RhythmEvent>& events, double tolerance);
// 先按 x 补写事件前的孤儿列，再逐事件落拍（休止清 tie 链）；末尾补写尾部孤儿列。
void place_event_beats(CellRhythmState& state, double tolerance);

// tie 状态机辅助（rhythm_events.cpp）：上一事件里同弦的合法前驱；dead 不作前驱，
// 休止/空拍/跳过格之后状态已被清空。
std::optional<int> predecessor_fret(const std::vector<writers::Note>& previous_notes, int string);

// 发声音高 = 调弦 + 品；调弦/弦号不可用时返回 -1（不猜）。
int sounding_pitch(const std::vector<int>& tuning, int string, int fret);

// 事件里一个 TAB 列音符及其发声音高：把 tie 弧按 head 音高对应到具体弦。
struct TabNoteSlot {
    const measure::TabNote* note{nullptr};
    int pitch{-1};
};

// 有 TAB 列的事件：逐音 note.tied + 弧按 head 音高对应到列音符；同音高多弦时用上一事件
// 同弦同品消歧，无法可靠对应时回退事件级规则（由调用方逐音校验同弦同品）。
std::vector<uint8_t> tab_tie_targets(const RhythmEvent& event,
                                     const std::vector<TabNoteSlot>& slots,
                                     const std::vector<writers::Note>& previous_notes);

// 无 TAB 列的事件：给延续符头找上一事件的前驱（同发声音高优先，唯一可用前驱兜底）。
int match_tie_predecessor(int pitch, const std::vector<writers::Note>& previous_notes,
                          const std::vector<uint8_t>& used, const std::vector<int>& tuning);

std::vector<RhythmEvent> collect_events(const skeleton::MeasureCrop& crop,
                                        const measure::StaffSymbols& symbols,
                                        const measure::RestData* rests,
                                        const PitchContext& pitch_context, int bar_ticks,
                                        int* unknown_heads, int* double_dots);

Beat beat_from_event(const RhythmEvent& event);

// 多小节休止：整小节休止，时值精确等于 bar_ticks。
std::optional<Beat> whole_bar_rest(int bar_ticks);

} // namespace aiaomr::writers::detail
