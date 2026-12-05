#pragma once

// writers/score_doc 内部：staff 节奏事件（时值/休止/tie/音高）的中间表示与推导。
// 只在 score_doc 内使用。

#include <cstddef>
#include <optional>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "staff_pitch.hpp"

namespace aiaomr::writers::detail {

int duration_ticks(DurationValue value, bool dotted);
int bar_ticks_for_crop(const skeleton::MeasureCrop& crop);
double tab_column_page_x(const skeleton::MeasureCrop& crop, double x_ratio);

struct RhythmEvent {
    double x{0.0};
    bool rest{false};
    DurationValue duration{DurationValue::kQuarter};
    bool dotted{false};
    bool tie_in{false};
    std::vector<int> heads;   // staff noteheads（和弦），rest 时为空
    std::vector<int> pitches; // 每个 head 的发声音高（MIDI）；-1=判不出，与 heads 等长
    bool duration_known{true};
};

std::vector<RhythmEvent> collect_events(const skeleton::MeasureCrop& crop,
                                        const measure::StaffSymbols& symbols,
                                        const measure::RestData* rests,
                                        const PitchContext& pitch_context, int* unknown_heads,
                                        int* double_dots);

Beat beat_from_event(const RhythmEvent& event);

// 多小节休止：整小节休止，时值精确等于 bar_ticks。
std::optional<Beat> whole_bar_rest(int bar_ticks);

} // namespace aiaomr::writers::detail
