#include "rhythm_internal.hpp"
#include "rhythm.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::writers::detail {
namespace {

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

// 多小节休止：每个展开小节一个整小节休止（时值精确等于小节 tick）。

void build_cell_rhythm(const skeleton::SkeletonResult& skeleton, const skeleton::MeasureCrop& crop,
                       const measure::MeasureCell& cell, const measure::StaffSymbols* symbols,
                       RhythmBuild& build) {
    int bar_ticks = bar_ticks_for_crop(crop);
    if (bar_ticks <= 0) {
        // 拍号未知时 writer 已按 4/4 写出（time_signature_defaulted lossy），
        // 多小节休止/整小节休止按同一默认拍号配平时值，不另猜拍号。
        bar_ticks = 3840;
    }
    if (crop.multi_rest_count > 1) {
        if (bar_ticks <= 0) {
            return;
        }
        if (const auto rest = whole_bar_rest(bar_ticks); rest.has_value()) {
            build.beats_by_display[crop.index] = std::vector<Beat>{*rest};
        } else {
            build.lossy_reasons.push_back(
                {"multi_rest_beat_unsupported",
                 "measure " + std::to_string(crop.index) + ": 多小节休止的整小节休止时值无法表达"});
        }
        return;
    }
    if (symbols == nullptr || cell.measure.has_value() == false) {
        return;
    }
    const measure::MeasureData& data = *cell.measure;
    if (data.abstain.has_value()) {
        return;
    }
    const measure::RestData* rests = cell.rests.has_value() ? &*cell.rests : nullptr;
    int unknown_heads = 0;
    int double_dots = 0;
    std::vector<RhythmEvent> events =
        collect_events(skeleton, crop, *symbols, rests, &unknown_heads, &double_dots);
    if (events.empty()) {
        return;
    }
    // TAB 列 → 最近的节奏事件；音高/是否有音来自 TAB，时值/休止来自 staff。
    const double deg = crop.deg > 0.0f ? crop.deg : 17.0;
    const double tolerance = 0.5 * deg;
    std::vector<bool> column_used(data.columns.size(), false);
    std::vector<std::vector<int>> columns_of_event(events.size());
    for (std::size_t column_index = 0; column_index < data.columns.size(); ++column_index) {
        const double x = tab_column_page_x(crop, data.columns[column_index].x_ratio);
        int best = -1;
        double best_dx = tolerance;
        for (std::size_t event_index = 0; event_index < events.size(); ++event_index) {
            if (events[event_index].rest) {
                continue;
            }
            const double dx = std::abs(events[event_index].x - x);
            if (dx <= best_dx) {
                best_dx = dx;
                best = static_cast<int>(event_index);
            }
        }
        if (best < 0) {
            continue;
        }
        columns_of_event[static_cast<std::size_t>(best)].push_back(static_cast<int>(column_index));
        column_used[column_index] = true;
    }
    std::vector<Beat> beats;
    beats.reserve(events.size());
    std::vector<writers::Note> previous_notes;
    for (std::size_t event_index = 0; event_index < events.size(); ++event_index) {
        const RhythmEvent& event = events[event_index];
        if (!event.duration_known) {
            // 时值读不出（如实心符头无符干、双附点）：不产 beat，写层按合计不符/空小节报 lossy。
            continue;
        }
        Beat beat = beat_from_event(event);
        if (!event.rest) {
            const std::vector<int>& columns = columns_of_event[event_index];
            if (columns.empty()) {
                // 连音（tie）延续：TAB 不重复写数字，音高沿用前一事件并标 tie。
                if (event.tie_in && !previous_notes.empty()) {
                    for (writers::Note note : previous_notes) {
                        note.kind = NoteKind::kTie;
                        beat.notes.push_back(std::move(note));
                    }
                    beats.push_back(std::move(beat));
                    continue;
                }
                // 有符头但 TAB 列没对上：时值保留，音高未知 → empty beat 占位。
                beat.kind = BeatKind::kEmpty;
                beat.text = "?";
                beat.notes.clear();
                beats.push_back(std::move(beat));
                continue;
            }
            int tie_dropped = 0;
            for (const int column_index : columns) {
                const measure::TabColumn& column =
                    data.columns[static_cast<std::size_t>(column_index)];
                for (const measure::TabNote& note : column.notes) {
                    writers::Note out = to_writer_note(note, false);
                    if (event.tie_in || note.tied) {
                        // tie 必须与前一同弦音同品；对不上说明连音弧配对/归属有误，
                        // 宁可降成普通音并记 lossy，也不写出坏 tie。
                        int previous = -1;
                        for (const writers::Note& prior : previous_notes) {
                            if (prior.string == note.string) {
                                previous = prior.fret;
                                break;
                            }
                        }
                        if (previous == note.fret) {
                            out.kind = NoteKind::kTie;
                            out.slides.clear();
                        } else {
                            out.kind = note.mute ? NoteKind::kDead : NoteKind::kNormal;
                            ++tie_dropped;
                        }
                    }
                    beat.notes.push_back(std::move(out));
                }
            }
            if (beat.notes.empty()) {
                beat.kind = BeatKind::kEmpty;
                beat.text = "?";
            }
            if (tie_dropped > 0) {
                build.lossy_reasons.push_back(
                    {"tie_dropped", "measure " + std::to_string(crop.index) + ": " +
                                        std::to_string(tie_dropped) +
                                        " 个 tie 与前一同弦音不同品，已降为普通音"});
            }
            previous_notes = beat.notes;
        }
        beats.push_back(std::move(beat));
    }
    if (!beats.empty()) {
        build.beats_by_display[crop.index] = std::move(beats);
    }
    int unmatched_columns = 0;
    for (const bool used : column_used) {
        if (!used) {
            ++unmatched_columns;
        }
    }
    if (unmatched_columns > 0) {
        build.lossy_reasons.push_back(
            {"tab_column_unmatched", "measure " + std::to_string(crop.index) + ": " +
                                         std::to_string(unmatched_columns) +
                                         " 个 TAB 列没有对应的 staff 节奏事件，未写出"});
    }
    if (unknown_heads > 0) {
        build.lossy_reasons.push_back(
            {"rhythm_unknown_duration", "measure " + std::to_string(crop.index) + ": " +
                                            std::to_string(unknown_heads) +
                                            " 个符头时值读不出，未写出"});
    }
    if (double_dots > 0) {
        build.lossy_reasons.push_back({"rhythm_double_dot", "measure " +
                                                                std::to_string(crop.index) + ": " +
                                                                std::to_string(double_dots) +
                                                                " 个双附点时值暂不支持，未写出"});
    }
}

} // namespace

RhythmBuild build_rhythm(const skeleton::SkeletonResult& skeleton,
                         const measure::MeasureResult& measures,
                         const std::vector<measure::StaffSymbols>& staff_symbols) {
    RhythmBuild build;
    std::map<int, const measure::StaffSymbols*> symbols_by_index;
    for (const measure::StaffSymbols& symbols : staff_symbols) {
        symbols_by_index[symbols.index] = &symbols;
    }
    std::map<int, const measure::MeasureCell*> cells_by_index;
    for (const measure::MeasureCell& cell : measures.cells) {
        cells_by_index[cell.index()] = &cell;
    }
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto cell_it = cells_by_index.find(crop.index);
        if (cell_it == cells_by_index.end()) {
            continue;
        }
        const auto symbols_it = symbols_by_index.find(crop.index);
        build_cell_rhythm(skeleton, crop, *cell_it->second,
                          symbols_it == symbols_by_index.end() ? nullptr : symbols_it->second,
                          build);
    }
    return build;
}

} // namespace aiaomr::writers::detail
