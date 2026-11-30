#include "beats.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <vector>

namespace aiaomr::writers::detail {

constexpr int kTicksPerQuarter = 960;

// 一小节的 tick 数；拍号非法/不能整除时返回 0。
int measure_ticks(int beats, int beat_type) {
    if (beats <= 0 || beat_type <= 0 || (kTicksPerQuarter * 4) % beat_type != 0) {
        return 0;
    }
    return beats * ((kTicksPerQuarter * 4) / beat_type);
}

std::optional<DurationValue> duration_for_ticks(int ticks) {
    switch (ticks) {
    case 3840:
        return DurationValue::kWhole;
    case 1920:
        return DurationValue::kHalf;
    case 960:
        return DurationValue::kQuarter;
    case 480:
        return DurationValue::kEighth;
    case 240:
        return DurationValue::kSixteenth;
    case 120:
        return DurationValue::kThirtySecond;
    case 60:
        return DurationValue::kSixtyFourth;
    default:
        return std::nullopt;
    }
}

writers::SlideKind map_slide(measure::SlideKind kind) {
    switch (kind) {
    case measure::SlideKind::kShiftSlideTo:
        return writers::SlideKind::kShiftSlideTo;
    case measure::SlideKind::kLegatoSlideTo:
        return writers::SlideKind::kLegatoSlideTo;
    case measure::SlideKind::kOutDownwards:
        return writers::SlideKind::kOutDownwards;
    case measure::SlideKind::kOutUpwards:
        return writers::SlideKind::kOutUpwards;
    case measure::SlideKind::kIntoFromBelow:
        return writers::SlideKind::kIntoFromBelow;
    case measure::SlideKind::kIntoFromAbove:
        return writers::SlideKind::kIntoFromAbove;
    }
    return writers::SlideKind::kShiftSlideTo;
}

writers::Note to_writer_note(const measure::TabNote& note) {
    writers::Note out;
    out.string = note.string;
    out.fret = note.fret;
    if (note.mute) {
        out.kind = writers::NoteKind::kDead;
    } else if (note.tied) {
        out.kind = writers::NoteKind::kTie;
    }
    if (note.slide_in.has_value()) {
        out.slides.push_back(map_slide(*note.slide_in));
    }
    if (note.slide_out.has_value()) {
        out.slides.push_back(map_slide(*note.slide_out));
    }
    return out;
}

// 拍网格量化：用拍号 beat 数做网格，TAB 列按 x_ratio 落到最近的拍/细分。
// 音高/是否有音来自 TAB；时值只取“每格一个标准时值”，读不出细分时退回整拍。
bool fill_tab_beats(Measure& measure, const measure::MeasureData& data) {
    const int bar_ticks = measure_ticks(measure.time_beats, measure.time_beat_type);
    if (bar_ticks <= 0) {
        return false;
    }
    int slots = 0;
    DurationValue duration = DurationValue::kQuarter;
    for (int subdivision : {1, 2, 4, 8}) {
        const int candidate = measure.time_beats * subdivision;
        if (candidate < static_cast<int>(data.columns.size())) {
            continue;
        }
        const auto candidate_duration = duration_for_ticks(bar_ticks / candidate);
        if (bar_ticks % candidate == 0 && candidate_duration.has_value()) {
            slots = candidate;
            duration = *candidate_duration;
            break;
        }
    }
    if (slots <= 0) {
        return false;
    }
    // 每个 TAB 列独占一个 slot：同拍同弦重复在 GP5 非法；列数 <= slots 时按 x 顺序
    // 贪心落位，保证顺序且不合并成“同弦和弦”。
    std::vector<int> slot_of(data.columns.size(), 0);
    std::vector<bool> used(static_cast<std::size_t>(slots), false);
    const int column_count = static_cast<int>(data.columns.size());
    for (int index = 0; index < column_count; ++index) {
        int desired = std::clamp(
            static_cast<int>(data.columns[static_cast<std::size_t>(index)].x_ratio * slots), 0,
            slots - 1);
        desired = std::min(desired, slots - (column_count - index));
        while (desired < slots && used[static_cast<std::size_t>(desired)]) {
            ++desired;
        }
        if (desired >= slots) {
            return false;
        }
        used[static_cast<std::size_t>(desired)] = true;
        slot_of[static_cast<std::size_t>(index)] = desired;
    }
    std::map<int, const measure::TabColumn*> column_by_slot;
    for (int index = 0; index < column_count; ++index) {
        column_by_slot[slot_of[static_cast<std::size_t>(index)]] =
            &data.columns[static_cast<std::size_t>(index)];
    }
    measure.beats.clear();
    measure.beats.reserve(static_cast<std::size_t>(slots));
    for (int slot = 0; slot < slots; ++slot) {
        Beat beat;
        beat.duration = duration;
        const auto found = column_by_slot.find(slot);
        if (found == column_by_slot.end()) {
            beat.kind = BeatKind::kRest;
            measure.beats.push_back(std::move(beat));
            continue;
        }
        for (const measure::TabNote& note : found->second->notes) {
            beat.notes.push_back(to_writer_note(note));
        }
        if (beat.notes.empty()) {
            beat.kind = BeatKind::kRest;
        }
        measure.beats.push_back(std::move(beat));
    }
    return true;
}

// 明确休止/多小节展开：按拍号填整拍休止（不猜音符）。
void fill_rest_beats(Measure& measure) {
    const int bar_ticks = measure_ticks(measure.time_beats, measure.time_beat_type);
    if (bar_ticks <= 0) {
        return;
    }
    if (const auto whole = duration_for_ticks(bar_ticks); whole.has_value()) {
        measure.beats.clear();
        Beat beat;
        beat.duration = *whole;
        beat.kind = BeatKind::kRest;
        measure.beats.push_back(std::move(beat));
        return;
    }
    const auto unit = duration_for_ticks(bar_ticks / measure.time_beats);
    if (!unit.has_value() || bar_ticks % measure.time_beats != 0) {
        return;
    }
    measure.beats.clear();
    measure.beats.reserve(static_cast<std::size_t>(measure.time_beats));
    for (int beat = 0; beat < measure.time_beats; ++beat) {
        Beat rest;
        rest.duration = *unit;
        rest.kind = BeatKind::kRest;
        measure.beats.push_back(std::move(rest));
    }
}

} // namespace aiaomr::writers::detail
