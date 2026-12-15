#include "rhythm_internal.hpp"
#include "rhythm.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "rhythm_align.hpp"
#include "staff_pitch.hpp"

namespace aiaomr::writers::detail {
namespace {

constexpr int kTicksPerQuarter = 960;
// 缺时值证据时的统一默认：四分音符。只用于“有一方存在就必须能写出音符”的兜底，
// 每次使用都记 lossy，绝不静默。
constexpr DurationValue kDefaultDuration = DurationValue::kQuarter;

writers::NoteKind note_kind(const measure::TabNote& note, bool tie_in) {
    if (note.mute) {
        return NoteKind::kDead;
    }
    if (tie_in || note.tied) {
        return NoteKind::kTie;
    }
    return NoteKind::kNormal;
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

writers::Note to_writer_note(const measure::TabNote& note, bool tie_in) {
    writers::Note out;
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

struct PlacedBeat {
    int tick{0};
    int ticks{0};
    double x{0.0};
    Beat beat;
};

skeleton::Clef effective_clef(const skeleton::ScoreMeta& meta, int display_index) {
    skeleton::Clef clef = meta.clef;
    for (const skeleton::ClefChange& change : meta.clef_changes) {
        if (change.measure > 0 && change.measure <= display_index) {
            clef = change.clef;
        }
    }
    return clef;
}

skeleton::KeySignature effective_key(const skeleton::ScoreMeta& meta, int display_index) {
    skeleton::KeySignature key;
    key.measure = 1;
    key.fifths = 0;
    key.major = true;
    if (meta.key.has_value()) {
        key = *meta.key;
    }
    for (const skeleton::KeySignature& change : meta.key_changes) {
        if (change.measure > 0 && change.measure <= display_index) {
            key = change;
        }
    }
    return key;
}

PitchContext pitch_context_for(const skeleton::ScoreMeta& meta, const ScoreHeader& header,
                               int display_index) {
    PitchContext context;
    context.clef = effective_clef(meta, display_index);
    context.key_fifths = effective_key(meta, display_index).fifths;
    context.tuning = header.tuning;
    context.fret_count = header.fret_count;
    context.clef_transpose = header.clef_transpose;
    return context;
}

} // namespace

void build_cell_rhythm(const skeleton::MeasureCrop& crop, const measure::MeasureCell* cell,
                       const measure::StaffSymbols* symbols, const PitchContext& pitch_context,
                       const EffectiveTimeSignature& time,
                       std::vector<writers::Note>& previous_notes, RhythmBuild& build) {
    // 拍号来自 effective_time_signature 单源（MeasureData.time → meta → 声明默认 4/4），
    // 与 assemble 写出的拍号同一口径；不读 crop.time_*，也不在这里另猜拍号。
    const int bar_ticks = bar_ticks_for_time(time);
    if (crop.multi_rest_count > 1) {
        previous_notes.clear(); // 多小节休止里没有音，tie 链不能跨过去
        if (const auto rest = whole_bar_rest(bar_ticks); rest.has_value()) {
            build.beats_by_display[crop.index] = std::vector<Beat>{*rest};
        } else {
            build.lossy_reasons.push_back(
                {"multi_rest_beat_unsupported",
                 "measure " + std::to_string(crop.index) + ": 多小节休止的整小节休止时值无法表达"});
        }
        return;
    }
    const measure::MeasureData* data =
        cell != nullptr && cell->measure.has_value() ? &*cell->measure : nullptr;
    const bool tab_usable = data != nullptr && !data->abstain.has_value();
    if (symbols == nullptr && !tab_usable) {
        previous_notes.clear();
        return; // 两方都没有：不产 beat
    }
    const measure::RestData* rests =
        cell != nullptr && cell->rests.has_value() ? &*cell->rests : nullptr;
    int unknown_heads = 0;
    int double_dots = 0;
    const std::vector<RhythmEvent> events =
        symbols == nullptr ? std::vector<RhythmEvent>{}
                           : collect_events(crop, *symbols, rests, pitch_context, bar_ticks,
                                            &unknown_heads, &double_dots);
    const std::vector<measure::TabColumn> no_columns;
    const std::vector<measure::TabColumn>& columns = tab_usable ? data->columns : no_columns;
    if (events.empty() && columns.empty()) {
        previous_notes.clear(); // 本格没有 beat，后面的音不能跨格接更早的音
        return;
    }
    const double deg = crop.deg > 0.0f ? crop.deg : 17.0;
    const double tolerance = align_tolerance(deg);

    std::vector<double> column_x;
    column_x.reserve(columns.size());
    for (const measure::TabColumn& column : columns) {
        column_x.push_back(tab_column_page_x(crop, column.x_ratio));
    }
    const std::vector<int> column_event = align_columns(events, column_x, tolerance);
    std::vector<std::vector<int>> columns_of_event(events.size());
    std::vector<int> unmatched_columns;
    for (std::size_t column_index = 0; column_index < column_event.size(); ++column_index) {
        const int event_index = column_event[column_index];
        if (event_index < 0) {
            unmatched_columns.push_back(static_cast<int>(column_index));
        } else {
            columns_of_event[static_cast<std::size_t>(event_index)].push_back(
                static_cast<int>(column_index));
        }
    }

    MeasureAlignment diagnostic;
    diagnostic.measure_index = crop.index;
    diagnostic.bar_ticks = bar_ticks;

    std::vector<PlacedBeat> placed;
    placed.reserve(events.size() + unmatched_columns.size());
    int tick = 0;
    int defaulted_durations = 0;
    int tie_dropped = 0;
    int staff_pitch_notes = 0;
    int orphans_written = 0;
    std::size_t next_orphan = 0;
    std::vector<uint8_t> orphan_written(unmatched_columns.size(), 0);
    // 孤儿列按 x 与事件交错写出：默认四分音符、保序；不再整列丢弃。
    const auto emit_orphan = [&](std::size_t slot) {
        const int column_index = unmatched_columns[slot];
        const measure::TabColumn& column = columns[static_cast<std::size_t>(column_index)];
        PlacedBeat item;
        item.tick = tick;
        item.ticks = duration_ticks(kDefaultDuration, false);
        item.x = column_x[static_cast<std::size_t>(column_index)];
        item.beat.duration = kDefaultDuration;
        item.beat.kind = BeatKind::kNormal;
        for (const measure::TabNote& note : column.notes) {
            writers::Note out = to_writer_note(note, false);
            if (note.tied) {
                const auto previous = predecessor_fret(previous_notes, note.string);
                if (!note.mute && previous.has_value() && *previous == note.fret) {
                    out.kind = NoteKind::kTie;
                    out.slides.clear();
                } else {
                    out.kind = note.mute ? NoteKind::kDead : NoteKind::kNormal;
                    ++tie_dropped;
                }
            }
            item.beat.notes.push_back(std::move(out));
        }
        if (item.beat.notes.empty()) {
            item.beat.kind = BeatKind::kEmpty;
            item.beat.text = "?";
        }
        previous_notes = item.beat.notes;
        AlignedColumn record;
        record.x = item.x;
        record.tick = tick;
        record.status = "defaulted";
        diagnostic.columns.push_back(std::move(record));
        orphan_written[slot] = 1;
        tick += item.ticks;
        ++orphans_written;
        placed.push_back(std::move(item));
    };
    // 落在休止符上的数字是证据冲突：仍丢弃并记 lossy（不能把音符写到休止上）。
    const auto orphan_over_rest = [&](int column_index) {
        const double x = column_x[static_cast<std::size_t>(column_index)];
        for (const RhythmEvent& event : events) {
            if (event.rest && std::abs(event.x - x) <= tolerance) {
                return true;
            }
        }
        return false;
    };

    for (std::size_t event_index = 0; event_index < events.size(); ++event_index) {
        while (next_orphan < unmatched_columns.size() &&
               column_x[static_cast<std::size_t>(unmatched_columns[next_orphan])] <
                   events[event_index].x - tolerance) {
            const int column_index = unmatched_columns[next_orphan];
            const std::size_t slot = next_orphan++;
            if (orphan_over_rest(column_index)) {
                continue;
            }
            emit_orphan(slot);
        }
        const RhythmEvent& event = events[event_index];
        DurationValue duration = event.duration;
        bool dotted = event.dotted;
        if (!event.duration_known) {
            duration = kDefaultDuration;
            dotted = false;
            ++defaulted_durations;
        }
        const int ticks = duration_ticks(duration, dotted);
        Beat beat;
        beat.duration = duration;
        beat.dotted = dotted;
        if (event.rest) {
            beat.kind = BeatKind::kRest;
            // 休止切断 tie 链：休止之后的音不能接休止（或空拍）之前的音。
            previous_notes.clear();
            placed.push_back(PlacedBeat{tick, ticks, event.x, std::move(beat)});
            tick += ticks;
            continue;
        }
        const std::vector<int>& event_columns = columns_of_event[event_index];
        if (event_columns.empty()) {
            // 无 TAB 列：tie 延续沿用上一事件音符；其余符头按谱面音高换算弦品。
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
            std::vector<writers::Note> built;
            int staff_pitch = 0;
            int dropped_ties = 0;
            bool complete = true;
            for (std::size_t head = 0; head < event.heads.size(); ++head) {
                const int pitch = head < event.pitches.size() ? event.pitches[head] : -1;
                if (tied_positions[head] != 0) {
                    const int prior = match_tie_predecessor(pitch, previous_notes, used_previous,
                                                            pitch_context.tuning);
                    if (prior >= 0) {
                        writers::Note note = previous_notes[static_cast<std::size_t>(prior)];
                        note.kind = NoteKind::kTie;
                        note.slides.clear();
                        used_previous[static_cast<std::size_t>(prior)] = 1;
                        built.push_back(std::move(note));
                        continue;
                    }
                    // 没有可靠前驱（休止/空拍/dead 之后或和弦对不上）：tie 丢失，按普通音补写。
                    ++dropped_ties;
                }
                if (pitch < 0) {
                    complete = false;
                    continue;
                }
                const auto position =
                    locate_fret(pitch, pitch_context.tuning, pitch_context.fret_count);
                if (!position.has_value()) {
                    complete = false;
                    continue;
                }
                writers::Note note;
                note.string = position->first;
                note.fret = position->second;
                note.kind = NoteKind::kNormal;
                built.push_back(std::move(note));
                ++staff_pitch;
            }
            if (complete) {
                beat.notes = std::move(built);
                staff_pitch_notes += staff_pitch;
                tie_dropped += dropped_ties;
            } else {
                // 任一符头判不出音高：整拍保留 empty，不写半截和弦；该拍的 tie 全部算丢。
                beat.notes.clear();
                tie_dropped += static_cast<int>(std::count(
                    tied_positions.begin(), tied_positions.end(), static_cast<uint8_t>(1)));
            }
            if (beat.notes.empty()) {
                beat.kind = BeatKind::kEmpty;
                beat.text = "?";
            }
        } else {
            std::vector<TabNoteSlot> slots;
            for (const int column_index : event_columns) {
                const measure::TabColumn& column = columns[static_cast<std::size_t>(column_index)];
                for (const measure::TabNote& note : column.notes) {
                    slots.push_back(TabNoteSlot{
                        &note, sounding_pitch(pitch_context.tuning, note.string, note.fret)});
                }
            }
            const std::vector<uint8_t> tie_targets = tab_tie_targets(event, slots, previous_notes);
            for (std::size_t slot = 0; slot < slots.size(); ++slot) {
                const measure::TabNote& note = *slots[slot].note;
                writers::Note out = to_writer_note(note, false);
                if (tie_targets[slot] != 0) {
                    // tie 必须与前一同弦音同品；休止/空拍/dead 之后没有前驱，对不上说明
                    // 连音弧配对/归属有误，宁可降成普通音并记 lossy，也不写出坏 tie。
                    const auto previous = predecessor_fret(previous_notes, note.string);
                    if (!note.mute && previous.has_value() && *previous == note.fret) {
                        out.kind = NoteKind::kTie;
                        out.slides.clear();
                    } else {
                        out.kind = note.mute ? NoteKind::kDead : NoteKind::kNormal;
                        ++tie_dropped;
                    }
                }
                beat.notes.push_back(std::move(out));
            }
            if (beat.notes.empty()) {
                beat.kind = BeatKind::kEmpty;
                beat.text = "?";
            }
            for (const int column_index : event_columns) {
                AlignedColumn record;
                record.x = column_x[static_cast<std::size_t>(column_index)];
                record.event_index = static_cast<int>(event_index);
                record.tick = tick;
                record.status = "matched";
                diagnostic.columns.push_back(std::move(record));
            }
        }
        if (event_columns.empty()) {
            ++diagnostic.events_without_columns;
        }
        previous_notes = beat.notes;
        placed.push_back(PlacedBeat{tick, ticks, event.x, std::move(beat)});
        tick += ticks;
    }
    while (next_orphan < unmatched_columns.size()) {
        const int column_index = unmatched_columns[next_orphan];
        const std::size_t slot = next_orphan++;
        if (orphan_over_rest(column_index)) {
            continue;
        }
        emit_orphan(slot);
    }
    // 未写出的孤儿列（落在休止上）：记录为 dropped。
    for (std::size_t slot = 0; slot < unmatched_columns.size(); ++slot) {
        if (orphan_written[slot] != 0) {
            continue;
        }
        const int column_index = unmatched_columns[slot];
        AlignedColumn record;
        record.x = column_x[static_cast<std::size_t>(column_index)];
        record.status = "dropped";
        ++diagnostic.columns_dropped;
        diagnostic.columns.push_back(std::move(record));
    }
    if (diagnostic.columns_dropped > 0) {
        build.lossy_reasons.push_back(
            {"column_over_rest", "measure " + std::to_string(crop.index) + ": " +
                                     std::to_string(diagnostic.columns_dropped) +
                                     " 个 TAB 数字落在休止符位置，未写出（证据冲突）"});
    }
    if (defaulted_durations > 0) {
        build.lossy_reasons.push_back(
            {"duration_defaulted", "measure " + std::to_string(crop.index) + ": " +
                                       std::to_string(defaulted_durations) +
                                       " 个符头时值读不出，按四分音符写出"});
    }
    if (orphans_written > 0) {
        build.lossy_reasons.push_back(
            {"column_no_head", "measure " + std::to_string(crop.index) + ": " +
                                   std::to_string(orphans_written) +
                                   " 个 TAB 数字没有符头时值证据，按四分音符补写"});
    }
    if (tie_dropped > 0) {
        build.lossy_reasons.push_back(
            {"tie_dropped", "measure " + std::to_string(crop.index) + ": " +
                                std::to_string(tie_dropped) +
                                " 个 tie 找不到同弦同品的前一音（休止/空拍/dead/跨事件），"
                                "已降为普通音"});
    }
    if (staff_pitch_notes > 0) {
        build.warnings.push_back("measure " + std::to_string(crop.index) + ": " +
                                 std::to_string(staff_pitch_notes) +
                                 " 个音符来自五线谱音高（TAB 无数字）");
    }

    if (!placed.empty()) {
        std::vector<Beat> beats;
        beats.reserve(placed.size());
        int beats_ticks = 0;
        for (PlacedBeat& item : placed) {
            beats_ticks += item.ticks;
            beats.push_back(std::move(item.beat));
        }
        build.beats_by_display[crop.index] = std::move(beats);
        diagnostic.beats_ticks = beats_ticks;
    }
    build.alignment.push_back(std::move(diagnostic));
}

RhythmBuild build_rhythm(const skeleton::SkeletonResult& skeleton,
                         const measure::MeasureResult& measures,
                         const std::vector<measure::StaffSymbols>& staff_symbols,
                         const ScoreHeader& header) {
    RhythmBuild build;
    std::map<int, const measure::StaffSymbols*> symbols_by_index;
    for (const measure::StaffSymbols& symbols : staff_symbols) {
        symbols_by_index[symbols.index] = &symbols;
    }
    std::map<int, const measure::MeasureCell*> cells_by_index;
    for (const measure::MeasureCell& cell : measures.cells) {
        cells_by_index[cell.index()] = &cell;
    }
    // tie 链跨相邻格携带：状态是上一非休止事件的音符；休止/空拍/跳过格会清空。
    std::vector<writers::Note> previous_notes;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto cell_it = cells_by_index.find(crop.index);
        const auto symbols_it = symbols_by_index.find(crop.index);
        const measure::StaffSymbols* symbols =
            symbols_it == symbols_by_index.end() ? nullptr : symbols_it->second;
        const measure::MeasureCell* cell =
            cell_it == cells_by_index.end() ? nullptr : cell_it->second;
        if (cell == nullptr && symbols == nullptr) {
            // 跳过的格（无 cell 且无 symbols）不能让 tie 链跨过去。
            previous_notes.clear();
            continue;
        }
        const PitchContext pitch_context = pitch_context_for(skeleton.meta, header, crop.index);
        const measure::MeasureData* data =
            cell != nullptr && cell->measure.has_value() ? &*cell->measure : nullptr;
        const EffectiveTimeSignature time =
            effective_time_signature(skeleton.meta, data, crop.index);
        build_cell_rhythm(crop, cell, symbols, pitch_context, time, previous_notes, build);
    }
    return build;
}

} // namespace aiaomr::writers::detail
