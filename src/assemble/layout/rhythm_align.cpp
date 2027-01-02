#include "rhythm_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/pitch.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/assemble/api.hpp"

namespace aiaomr::assemble::detail {
namespace {

// 缺时值证据时的统一默认：四分音符。只用于“有一方存在就必须能写出音符”的兜底，
// 每次使用都记 lossy，绝不静默。
constexpr DurationValue kDefaultDuration = DurationValue::kQuarter;

assemble::NoteKind note_kind(const measure::TabNote& note, bool tie_in) {
    if (note.mute) {
        return NoteKind::kDead;
    }
    if (tie_in || note.tied) {
        return NoteKind::kTie;
    }
    return NoteKind::kNormal;
}

assemble::SlideKind map_slide(measure::SlideKind kind) {
    switch (kind) {
    case measure::SlideKind::kShiftSlideTo:
        return assemble::SlideKind::kShiftSlideTo;
    case measure::SlideKind::kLegatoSlideTo:
        return assemble::SlideKind::kLegatoSlideTo;
    case measure::SlideKind::kOutDownwards:
        return assemble::SlideKind::kOutDownwards;
    case measure::SlideKind::kOutUpwards:
        return assemble::SlideKind::kOutUpwards;
    case measure::SlideKind::kIntoFromBelow:
        return assemble::SlideKind::kIntoFromBelow;
    case measure::SlideKind::kIntoFromAbove:
        return assemble::SlideKind::kIntoFromAbove;
    }
    return assemble::SlideKind::kShiftSlideTo;
}

assemble::Note to_writer_note(const measure::TabNote& note, bool tie_in) {
    assemble::Note out;
    out.string = note.string;
    out.fret = note.fret;
    out.kind = note_kind(note, tie_in);
    if (note.slide_in.has_value()) {
        out.slides.push_back(map_slide(*note.slide_in));
    }
    if (note.slide_out.has_value()) {
        out.slides.push_back(map_slide(*note.slide_out));
    }
    return out;
}

std::optional<int> predecessor_fret(const std::vector<assemble::Note>& previous_notes, int string) {
    for (const assemble::Note& prior : previous_notes) {
        if (prior.string != string) {
            continue;
        }
        if (prior.kind == NoteKind::kDead) {
            return std::nullopt;
        }
        return prior.fret;
    }
    return std::nullopt;
}

int sounding_pitch(const std::vector<int>& tuning, int string, int fret) {
    if (string < 1 || static_cast<std::size_t>(string) > tuning.size()) {
        return -1;
    }
    return tuning[static_cast<std::size_t>(string - 1)] + fret;
}

struct TabNoteSlot {
    const measure::TabNote* note{nullptr};
    int pitch{-1};
};

std::vector<uint8_t> tab_tie_targets(const RhythmEvent& event,
                                     const std::vector<TabNoteSlot>& slots,
                                     const std::vector<assemble::Note>& previous_notes) {
    std::vector<uint8_t> targets(slots.size(), 0);
    for (std::size_t index = 0; index < slots.size(); ++index) {
        if (slots[index].note->tied) {
            targets[index] = 1;
        }
    }
    bool unresolved = false;
    if (event.tie_in_heads.empty()) {
        unresolved = event.tie_in; // 构造出的旧式事件只有事件级 tie_in
    } else {
        for (const int head : event.tie_in_heads) {
            if (head < 0 || static_cast<std::size_t>(head) >= event.pitches.size()) {
                unresolved = true;
                continue;
            }
            const int pitch = event.pitches[static_cast<std::size_t>(head)];
            std::vector<std::size_t> candidates;
            if (pitch >= 0) {
                for (std::size_t index = 0; index < slots.size(); ++index) {
                    if (slots[index].pitch == pitch) {
                        candidates.push_back(index);
                    }
                }
            }
            if (candidates.size() == 1) {
                targets[candidates.front()] = 1;
                continue;
            }
            std::vector<std::size_t> matching;
            for (const std::size_t index : candidates) {
                const measure::TabNote& note = *slots[index].note;
                const auto previous = predecessor_fret(previous_notes, note.string);
                if (previous.has_value() && *previous == note.fret) {
                    matching.push_back(index);
                }
            }
            if (matching.size() == 1) {
                targets[matching.front()] = 1;
            } else if (matching.size() > 1) {
                for (const std::size_t index : matching) {
                    targets[index] = 1;
                }
            } else {
                unresolved = true;
            }
        }
    }
    if (!unresolved) {
        return targets;
    }
    if (slots.size() == 1) {
        targets[0] = 1; // 单音事件：弧指的就是它，沿用旧语义
        return targets;
    }
    for (std::size_t index = 0; index < slots.size(); ++index) {
        targets[index] = 1;
    }
    return targets;
}

int match_tie_predecessor(int pitch, const std::vector<assemble::Note>& previous_notes,
                          const std::vector<uint8_t>& used, const std::vector<int>& tuning) {
    if (pitch >= 0) {
        for (std::size_t prior = 0; prior < previous_notes.size(); ++prior) {
            if (used[prior] != 0 || previous_notes[prior].kind == NoteKind::kDead) {
                continue;
            }
            const assemble::Note& note = previous_notes[prior];
            if (sounding_pitch(tuning, note.string, note.fret) == pitch) {
                return static_cast<int>(prior);
            }
        }
    }
    int only = -1;
    int available = 0;
    for (std::size_t prior = 0; prior < previous_notes.size(); ++prior) {
        if (used[prior] != 0 || previous_notes[prior].kind == NoteKind::kDead) {
            continue;
        }
        only = static_cast<int>(prior);
        ++available;
    }
    return available == 1 ? only : -1;
}

void fill_staff_pitch_beat(const RhythmEvent& event, const PitchContext& pitch_context,
                           const std::vector<assemble::Note>& previous_notes, Beat& beat,
                           int& staff_pitch_notes, int& tie_dropped) {
    // staff-only 轨（无 TAB 调弦）：event.pitches 已经是写谱
    // MIDI（PitchContext.clef_transpose=0）， 直接写 written_pitch，不定位弦品；tie
    // 按写谱音高匹配前驱。
    const bool staff_only = pitch_context.tuning.empty();
    // 无 TAB 列：tie 延续沿用上一事件音符；其余符头按谱面音高换算弦品。
    // 同拍多个音高必须落在不同弦上（同一拍同一弦不允许重复音），整组一起分配弦/品。
    std::vector<uint8_t> tied_positions(event.heads.size(), 0);
    if (event.tie_in && event.tie_in_heads.empty()) {
        std::fill(tied_positions.begin(), tied_positions.end(), static_cast<uint8_t>(1));
    } else {
        for (const int head : event.tie_in_heads) {
            if (head >= 0 && static_cast<std::size_t>(head) < tied_positions.size()) {
                tied_positions[static_cast<std::size_t>(head)] = 1;
            }
        }
    }
    std::vector<uint8_t> used_previous(previous_notes.size(), 0);
    std::vector<std::optional<assemble::Note>> ordered(event.heads.size());
    std::vector<std::pair<std::size_t, int>> pending; // (head 下标, 发声音高)
    std::vector<int> blocked_strings;                 // tie 延续已占用的弦
    int staff_pitch = 0;
    int dropped_ties = 0;
    bool complete = true;
    for (std::size_t head = 0; head < event.heads.size(); ++head) {
        const int pitch = head < event.pitches.size() ? event.pitches[head] : -1;
        if (tied_positions[head] != 0) {
            int prior = -1;
            if (staff_only) {
                int matches = 0;
                for (std::size_t candidate = 0; candidate < previous_notes.size(); ++candidate) {
                    const assemble::Note& note = previous_notes[candidate];
                    if (used_previous[candidate] != 0 || note.kind == NoteKind::kDead ||
                        !note.written_pitch.has_value() || note.written_pitch->midi != pitch) {
                        continue;
                    }
                    prior = static_cast<int>(candidate);
                    ++matches;
                }
                if (matches != 1) {
                    prior = -1;
                }
            } else {
                prior = match_tie_predecessor(pitch, previous_notes, used_previous,
                                              pitch_context.tuning);
            }
            if (prior >= 0) {
                assemble::Note note = previous_notes[static_cast<std::size_t>(prior)];
                note.kind = NoteKind::kTie;
                note.slides.clear();
                used_previous[static_cast<std::size_t>(prior)] = 1;
                if (!staff_only) {
                    blocked_strings.push_back(note.string);
                }
                ordered[head] = std::move(note);
                continue;
            }
            // 没有可靠前驱（休止/空拍/dead 之后或和弦对不上）：tie 丢失，按普通音补写。
            ++dropped_ties;
        }
        if (pitch < 0) {
            complete = false;
            continue;
        }
        if (staff_only) {
            const auto written = common::pitch_from_midi(pitch, pitch_context.key_fifths);
            if (!written.has_value()) {
                complete = false;
                continue;
            }
            assemble::Note note;
            note.kind = NoteKind::kNormal;
            note.written_pitch = *written;
            ordered[head] = std::move(note);
            ++staff_pitch;
            continue;
        }
        pending.emplace_back(head, pitch);
    }
    if (complete && !pending.empty()) {
        std::vector<int> pitches;
        pitches.reserve(pending.size());
        for (const auto& [head, pitch] : pending) {
            pitches.push_back(pitch);
        }
        const auto assigned = locate_chord_frets(pitches, pitch_context.tuning,
                                                 pitch_context.fret_count, blocked_strings);
        if (!assigned.has_value()) {
            complete = false;
        } else {
            for (std::size_t index = 0; index < pending.size(); ++index) {
                assemble::Note note;
                note.string = (*assigned)[index].first;
                note.fret = (*assigned)[index].second;
                note.kind = NoteKind::kNormal;
                ordered[pending[index].first] = std::move(note);
            }
            staff_pitch += static_cast<int>(pending.size());
        }
    }
    if (complete) {
        for (std::optional<assemble::Note>& note : ordered) {
            beat.notes.push_back(std::move(*note));
        }
        staff_pitch_notes += staff_pitch;
        tie_dropped += dropped_ties;
    } else {
        // 任一符头判不出音高/无可行弦分配：整拍保留 empty，不写半截和弦；该拍的 tie 全部算丢。
        beat.notes.clear();
        tie_dropped += static_cast<int>(
            std::count(tied_positions.begin(), tied_positions.end(), static_cast<uint8_t>(1)));
    }
    if (beat.notes.empty()) {
        beat.kind = BeatKind::kEmpty;
        beat.text = "?";
    }
}

// tie 必须与前一同弦音同品；休止/空拍/dead 之后没有前驱，对不上说明连音弧配对/归属有误，
// 宁可降成普通音并记 lossy，也不写出坏 tie。
void apply_tab_tie(assemble::Note& out, const measure::TabNote& note, CellRhythmState& state) {
    const auto previous = predecessor_fret(state.previous_notes, note.string);
    if (!note.mute && previous.has_value() && *previous == note.fret) {
        out.kind = NoteKind::kTie;
        out.slides.clear();
    } else {
        out.kind = note.mute ? NoteKind::kDead : NoteKind::kNormal;
        ++state.tie_dropped;
    }
}

} // namespace

double align_tolerance(double deg) {
    return 0.75 * deg;
}

std::vector<int> align_columns(const std::vector<RhythmEvent>& events,
                               const std::vector<double>& column_x, double tolerance) {
    // 只允许音符事件接数字：休止没有符头，不能承接 TAB 数字。
    std::vector<int> event_indices;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (!events[i].rest) {
            event_indices.push_back(static_cast<int>(i));
        }
    }
    const std::size_t n = event_indices.size();
    const std::size_t m = column_x.size();
    std::vector<int> column_event(m, -1);
    if (n == 0 || m == 0) {
        return column_event;
    }
    // score = 命中数 * 1000 - 归一化距离；skip 得 0，同等命中数下优先近距离。
    struct Cell {
        int score{0};
        int prev_i{-1};
        int prev_j{-1};
        bool matched{false};
    };
    std::vector<std::vector<Cell>> dp(n + 1, std::vector<Cell>(m + 1));
    for (std::size_t i = 1; i <= n; ++i) {
        for (std::size_t j = 1; j <= m; ++j) {
            Cell best = dp[i - 1][j];
            const Cell& skip_column = dp[i][j - 1];
            if (skip_column.score > best.score) {
                best = skip_column;
            }
            const double dx = std::abs(events[static_cast<std::size_t>(event_indices[i - 1])].x -
                                       column_x[j - 1]);
            if (dx <= tolerance) {
                Cell matched = dp[i - 1][j - 1];
                matched.score += 1000 - static_cast<int>(std::lround(1000.0 * dx / tolerance));
                matched.prev_i = static_cast<int>(i - 1);
                matched.prev_j = static_cast<int>(j - 1);
                matched.matched = true;
                if (matched.score > best.score) {
                    best = matched;
                }
            }
            dp[i][j] = best;
        }
    }
    std::size_t i = n;
    std::size_t j = m;
    while (i > 0 && j > 0) {
        const Cell& cell = dp[i][j];
        if (cell.matched && cell.prev_i == static_cast<int>(i - 1) &&
            cell.prev_j == static_cast<int>(j - 1)) {
            column_event[j - 1] = event_indices[i - 1];
            i = static_cast<std::size_t>(cell.prev_i);
            j = static_cast<std::size_t>(cell.prev_j);
            continue;
        }
        if (dp[i - 1][j].score == cell.score) {
            --i;
        } else {
            --j;
        }
    }
    return column_event;
}

ColumnAlignment align_events_to_columns(const skeleton::MeasureCrop& crop,
                                        const std::vector<measure::TabColumn>& columns,
                                        const std::vector<RhythmEvent>& events, double tolerance) {
    ColumnAlignment aligned;
    aligned.x.reserve(columns.size());
    for (const measure::TabColumn& column : columns) {
        aligned.x.push_back(skeleton::tab_page_x(crop, column.x_ratio));
    }
    const std::vector<int> column_event = align_columns(events, aligned.x, tolerance);
    aligned.columns_of_event.resize(events.size());
    for (std::size_t column_index = 0; column_index < column_event.size(); ++column_index) {
        const int event_index = column_event[column_index];
        if (event_index < 0) {
            aligned.unmatched.push_back(static_cast<int>(column_index));
        } else {
            aligned.columns_of_event[static_cast<std::size_t>(event_index)].push_back(
                static_cast<int>(column_index));
        }
    }
    return aligned;
}

void fill_tab_beat(const RhythmEvent& event, int event_index, int tick, Beat& beat,
                   const std::vector<int>& event_columns, CellRhythmState& state) {
    std::vector<TabNoteSlot> slots;
    for (const int column_index : event_columns) {
        const measure::TabColumn& column = state.columns[static_cast<std::size_t>(column_index)];
        for (const measure::TabNote& note : column.notes) {
            slots.push_back(TabNoteSlot{
                &note, sounding_pitch(state.pitch_context.tuning, note.string, note.fret)});
        }
    }
    // 交叉校验：TAB 声音事实为主；与谱面音高不一致只记 warning（不 lossy，不改写）。
    if (!event.pitches.empty()) {
        std::vector<int> staff_pitches;
        bool known = true;
        for (const int pitch : event.pitches) {
            if (pitch < 0) {
                known = false;
                break;
            }
            staff_pitches.push_back(pitch);
        }
        std::vector<int> tab_pitches;
        if (known) {
            for (const TabNoteSlot& slot : slots) {
                if (slot.pitch < 0) {
                    known = false;
                    break;
                }
                tab_pitches.push_back(slot.pitch);
            }
        }
        if (known) {
            std::sort(staff_pitches.begin(), staff_pitches.end());
            std::sort(tab_pitches.begin(), tab_pitches.end());
            if (staff_pitches != tab_pitches) {
                ++state.pitch_mismatches;
            }
        }
    }
    const std::vector<uint8_t> tie_targets = tab_tie_targets(event, slots, state.previous_notes);
    for (std::size_t slot = 0; slot < slots.size(); ++slot) {
        const measure::TabNote& note = *slots[slot].note;
        assemble::Note out = to_writer_note(note, false);
        if (tie_targets[slot] != 0) {
            apply_tab_tie(out, note, state);
        }
        beat.notes.push_back(std::move(out));
    }
    if (beat.notes.empty()) {
        beat.kind = BeatKind::kEmpty;
        beat.text = "?";
    }
    for (const int column_index : event_columns) {
        AlignedColumn record;
        record.x = state.column_x[static_cast<std::size_t>(column_index)];
        record.event_index = event_index;
        record.tick = tick;
        record.status = "matched";
        state.diagnostic.columns.push_back(std::move(record));
    }
}

void emit_orphan_beat(int column_index, double x, CellRhythmState& state) {
    const measure::TabColumn& column = state.columns[static_cast<std::size_t>(column_index)];
    PlacedBeat item;
    item.tick = state.tick;
    item.ticks = duration_ticks(kDefaultDuration, false);
    item.x = x;
    item.beat.duration = kDefaultDuration;
    item.beat.kind = BeatKind::kNormal;
    for (const measure::TabNote& note : column.notes) {
        assemble::Note out = to_writer_note(note, false);
        if (note.tied) {
            apply_tab_tie(out, note, state);
        }
        item.beat.notes.push_back(std::move(out));
    }
    if (item.beat.notes.empty()) {
        item.beat.kind = BeatKind::kEmpty;
        item.beat.text = "?";
    }
    state.previous_notes = item.beat.notes;
    AlignedColumn record;
    record.x = item.x;
    record.tick = state.tick;
    record.status = "defaulted";
    state.diagnostic.columns.push_back(std::move(record));
    state.tick += item.ticks;
    state.placed.push_back(std::move(item));
}

bool orphan_over_rest(int column_index, const std::vector<double>& column_x,
                      const std::vector<RhythmEvent>& events, double tolerance) {
    const double x = column_x[static_cast<std::size_t>(column_index)];
    for (const RhythmEvent& event : events) {
        if (event.rest && std::abs(event.x - x) <= tolerance) {
            return true;
        }
    }
    return false;
}

void place_event_beats(CellRhythmState& state, double tolerance) {
    // 有多个 voice 时每个 voice 独立推进 tick（同 onset 的两个 stem 不能先后相加）。
    // 无 voice 的旧路径完全不变。
    int voice_count = 0;
    for (const RhythmEvent& event : state.events) {
        voice_count = std::max(voice_count, event.voice + 1);
    }
    const bool voiced = voice_count > 1;
    std::vector<int> voice_ticks(static_cast<std::size_t>(voice_count), 0);
    std::vector<std::vector<Note>> voice_previous(static_cast<std::size_t>(voice_count));
    if (voiced) {
        // 各 voice 从跨格载体恢复自己的链（此前只有 voice 0 能接上一格）。
        for (int voice = 0; voice < voice_count; ++voice) {
            voice_previous[static_cast<std::size_t>(voice)] =
                state.previous[static_cast<std::size_t>(voice)];
        }
    }
    // 孤儿列按 x 与事件交错写出：默认四分音符、保序；不再整列丢弃。
    const auto emit_orphan = [&](std::size_t slot) {
        const int column_index = state.unmatched_columns[slot];
        emit_orphan_beat(column_index, state.column_x[static_cast<std::size_t>(column_index)],
                         state);
        state.orphan_written[slot] = 1;
        ++state.orphans_written;
    };
    std::size_t next_orphan = 0;
    for (std::size_t event_index = 0; event_index < state.events.size(); ++event_index) {
        while (next_orphan < state.unmatched_columns.size() &&
               state.column_x[static_cast<std::size_t>(state.unmatched_columns[next_orphan])] <
                   state.events[event_index].x - tolerance) {
            const int column_index = state.unmatched_columns[next_orphan];
            const std::size_t slot = next_orphan++;
            if (orphan_over_rest(column_index, state.column_x, state.events, tolerance)) {
                continue;
            }
            emit_orphan(slot);
        }
        const RhythmEvent& event = state.events[event_index];
        const int voice = event.voice;
        if (voiced) {
            state.tick = voice_ticks[static_cast<std::size_t>(voice)];
            state.previous_notes = voice_previous[static_cast<std::size_t>(voice)];
        }
        DurationValue duration = event.duration;
        bool dotted = event.dotted;
        if (!event.duration_known) {
            duration = kDefaultDuration;
            dotted = false;
            ++state.defaulted_durations;
        }
        const int ticks = duration_ticks(duration, dotted);
        Beat beat;
        beat.voice = event.voice;
        beat.duration = duration;
        beat.dotted = dotted;
        if (event.rest) {
            beat.kind = BeatKind::kRest;
            // 休止切断 tie 链：休止之后的音不能接休止（或空拍）之前的音。
            state.previous_notes.clear();
            state.placed.push_back(PlacedBeat{state.tick, ticks, event.x,
                                              static_cast<int>(event_index), std::move(beat)});
            state.tick += ticks;
            if (voiced) {
                voice_ticks[static_cast<std::size_t>(voice)] = state.tick;
                voice_previous[static_cast<std::size_t>(voice)] = state.previous_notes;
            }
            continue;
        }
        const std::vector<int>& event_columns = state.columns_of_event[event_index];
        if (event_columns.empty()) {
            fill_staff_pitch_beat(event, state.pitch_context, state.previous_notes, beat,
                                  state.staff_pitch_notes, state.tie_dropped);
        } else {
            fill_tab_beat(event, static_cast<int>(event_index), state.tick, beat, event_columns,
                          state);
        }
        if (event_columns.empty()) {
            ++state.diagnostic.events_without_columns;
        }
        state.previous_notes = beat.notes;
        state.placed.push_back(
            PlacedBeat{state.tick, ticks, event.x, static_cast<int>(event_index), std::move(beat)});
        state.tick += ticks;
        if (voiced) {
            voice_ticks[static_cast<std::size_t>(voice)] = state.tick;
            voice_previous[static_cast<std::size_t>(voice)] = state.previous_notes;
        }
    }
    while (next_orphan < state.unmatched_columns.size()) {
        const int column_index = state.unmatched_columns[next_orphan];
        const std::size_t slot = next_orphan++;
        if (orphan_over_rest(column_index, state.column_x, state.events, tolerance)) {
            continue;
        }
        emit_orphan(slot);
    }
    if (voiced) {
        state.tick = voice_ticks[0];
        for (int voice = 0; voice < voice_count; ++voice) {
            state.previous[static_cast<std::size_t>(voice)] =
                voice_previous[static_cast<std::size_t>(voice)];
        }
        state.previous_notes = voice_previous[0];
    } else {
        // 单声部：孤儿列/事件对工作链的修改要回写跨格载体。
        state.previous[0] = state.previous_notes;
    }
}

void apply_pair_slides(CellRhythmState& state) {
    if (!(state.pitch_context.tuning.size() > 0)) {
        // 调弦不可用时无法按音高对应音符：全部记为 drop（不写坏目标）。
        for (const RhythmEvent& event : state.events) {
            state.slide_dropped += static_cast<int>(event.pair_slides.size());
        }
        return;
    }
    std::vector<int> placed_of_event(state.events.size(), -1);
    for (std::size_t placed_index = 0; placed_index < state.placed.size(); ++placed_index) {
        const int event_index = state.placed[placed_index].event_index;
        if (event_index >= 0 && static_cast<std::size_t>(event_index) < placed_of_event.size()) {
            placed_of_event[static_cast<std::size_t>(event_index)] = static_cast<int>(placed_index);
        }
    }
    const auto pitch_of = [&state](const assemble::Note& note) {
        if (state.pitch_context.tuning.empty()) {
            return note.written_pitch.has_value() ? note.written_pitch->midi : -1;
        }
        return sounding_pitch(state.pitch_context.tuning, note.string, note.fret);
    };
    for (std::size_t event_index = 0; event_index < state.events.size(); ++event_index) {
        const RhythmEvent& event = state.events[event_index];
        if (event.pair_slides.empty()) {
            continue;
        }
        for (const RhythmSlide& slide : event.pair_slides) {
            ++state.slide_dropped; // 默认失败；校验通过后在末尾减回
            // 同一个起点 head 有多条 pair：歧义，全部不写。
            int same_from = 0;
            for (const RhythmSlide& other : event.pair_slides) {
                if (other.from_head == slide.from_head) {
                    ++same_from;
                }
            }
            if (same_from != 1) {
                continue;
            }
            int origin_head_pos = -1;
            for (std::size_t pos = 0; pos < event.heads.size(); ++pos) {
                if (event.heads[pos] == slide.from_head) {
                    origin_head_pos = static_cast<int>(pos);
                    break;
                }
            }
            if (origin_head_pos < 0 ||
                static_cast<std::size_t>(origin_head_pos) >= event.pitches.size()) {
                continue;
            }
            const int origin_pitch = event.pitches[static_cast<std::size_t>(origin_head_pos)];
            const int origin_placed = placed_of_event[event_index];
            if (origin_pitch < 0 || origin_placed < 0) {
                continue;
            }
            const Beat& origin_beat = state.placed[static_cast<std::size_t>(origin_placed)].beat;
            if (origin_beat.kind != BeatKind::kNormal) {
                continue;
            }
            int origin_note_index = -1;
            for (std::size_t index = 0; index < origin_beat.notes.size(); ++index) {
                if (pitch_of(origin_beat.notes[index]) != origin_pitch) {
                    continue;
                }
                if (origin_note_index >= 0) {
                    origin_note_index = -2; // 和弦同音高多弦：歧义
                    break;
                }
                origin_note_index = static_cast<int>(index);
            }
            if (origin_note_index < 0) {
                continue;
            }
            assemble::Note& origin_note =
                state.placed[static_cast<std::size_t>(origin_placed)]
                    .beat.notes[static_cast<std::size_t>(origin_note_index)];
            if (origin_note.kind != NoteKind::kNormal) {
                continue; // tie/dead 优先，不能带 pair slide
            }
            // 目标必须是后续同弦事件：中间不能夹休止/空拍/同弦音（含孤儿列拍）。
            if (slide.to_event <= static_cast<int>(event_index) ||
                static_cast<std::size_t>(slide.to_event) >= state.events.size()) {
                continue;
            }
            const int dest_placed = placed_of_event[static_cast<std::size_t>(slide.to_event)];
            if (dest_placed <= origin_placed) {
                continue;
            }
            bool dest_ok = true;
            for (int placed_index = origin_placed + 1; placed_index < dest_placed; ++placed_index) {
                const Beat& between = state.placed[static_cast<std::size_t>(placed_index)].beat;
                if (between.kind != BeatKind::kNormal) {
                    dest_ok = false;
                    break;
                }
                for (const assemble::Note& note : between.notes) {
                    if (note.string == origin_note.string) {
                        dest_ok = false;
                        break;
                    }
                }
                if (!dest_ok) {
                    break;
                }
            }
            if (!dest_ok) {
                continue;
            }
            const Beat& dest_beat = state.placed[static_cast<std::size_t>(dest_placed)].beat;
            if (dest_beat.kind != BeatKind::kNormal) {
                continue;
            }
            int dest_note_index = -1;
            for (std::size_t index = 0; index < dest_beat.notes.size(); ++index) {
                if (dest_beat.notes[index].string != origin_note.string) {
                    continue;
                }
                if (dest_note_index >= 0) {
                    dest_note_index = -2;
                    break;
                }
                dest_note_index = static_cast<int>(index);
            }
            if (dest_note_index < 0) {
                continue;
            }
            const assemble::Note& dest_note =
                dest_beat.notes[static_cast<std::size_t>(dest_note_index)];
            if (dest_note.kind != NoteKind::kNormal) {
                continue;
            }
            const RhythmEvent& dest_event = state.events[static_cast<std::size_t>(slide.to_event)];
            int dest_head_pos = -1;
            for (std::size_t pos = 0; pos < dest_event.heads.size(); ++pos) {
                if (dest_event.heads[pos] == slide.to_head) {
                    dest_head_pos = static_cast<int>(pos);
                    break;
                }
            }
            if (dest_head_pos < 0 ||
                static_cast<std::size_t>(dest_head_pos) >= dest_event.pitches.size()) {
                continue;
            }
            const int dest_pitch = dest_event.pitches[static_cast<std::size_t>(dest_head_pos)];
            if (dest_pitch < 0 || pitch_of(dest_note) != dest_pitch) {
                continue;
            }
            // 通过：起点音记 kLegatoSlideTo/kShiftSlideTo；目标 writer 按 slides 语义表达或记
            // lossy。
            origin_note.slides.push_back(slide.legato ? assemble::SlideKind::kLegatoSlideTo
                                                      : assemble::SlideKind::kShiftSlideTo);
            --state.slide_dropped;
        }
    }
}

} // namespace aiaomr::assemble::detail
