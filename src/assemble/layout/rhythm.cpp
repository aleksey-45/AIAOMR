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
#include "aiaomr/assemble/api.hpp"
#include "staff_pitch.hpp"
#include "tracks/model.hpp"

namespace aiaomr::assemble::detail {
namespace {

PitchContext pitch_context_for(const skeleton::ScoreMeta& meta, const ScoreHeader& header,
                               const TargetStaffMeta& target_meta, int display_index) {
    PitchContext context;
    if (target_meta.legacy_curves) {
        context.clef = effective_clef(meta, display_index);
        context.key_fifths = effective_key(meta, display_index).fifths;
    } else {
        const auto effective = target_meta.effective.find(display_index);
        if (effective != target_meta.effective.end()) {
            context.clef = effective->second.clef;
            context.key_fifths =
                effective->second.key.has_value() ? effective->second.key->fifths : 0;
        } else {
            context.clef = target_meta.clef;
            context.key_fifths = target_meta.key_fifths;
        }
    }
    context.tuning = header.tuning;
    context.fret_count = header.fret_count;
    context.clef_transpose = header.clef_transpose;
    return context;
}

// 收尾：未写出的孤儿列记 dropped、按旧顺序发 lossy/warning、把拍子与对齐诊断交给 build。
void finalize_cell_rhythm(CellRhythmState& state, RhythmBuild& build) {
    // 未写出的孤儿列（落在休止上）：记录为 dropped。
    for (std::size_t slot = 0; slot < state.unmatched_columns.size(); ++slot) {
        if (state.orphan_written[slot] != 0) {
            continue;
        }
        const int column_index = state.unmatched_columns[slot];
        AlignedColumn record;
        record.x = state.column_x[static_cast<std::size_t>(column_index)];
        record.status = "dropped";
        ++state.diagnostic.columns_dropped;
        state.diagnostic.columns.push_back(std::move(record));
    }
    if (state.diagnostic.columns_dropped > 0) {
        build.lossy_reasons.push_back(
            {"column_over_rest", "measure " + std::to_string(state.crop.index) + ": " +
                                     std::to_string(state.diagnostic.columns_dropped) +
                                     " 个 TAB 数字落在休止符位置，未写出（证据冲突）"});
    }
    if (state.defaulted_durations > 0) {
        build.lossy_reasons.push_back(
            {"duration_defaulted", "measure " + std::to_string(state.crop.index) + ": " +
                                       std::to_string(state.defaulted_durations) +
                                       " 个符头时值读不出，按四分音符写出"});
    }
    if (state.orphans_written > 0) {
        build.lossy_reasons.push_back(
            {"column_no_head", "measure " + std::to_string(state.crop.index) + ": " +
                                   std::to_string(state.orphans_written) +
                                   " 个 TAB 数字没有符头时值证据，按四分音符补写"});
    }
    if (state.tie_dropped > 0) {
        build.lossy_reasons.push_back(
            {"tie_dropped", "measure " + std::to_string(state.crop.index) + ": " +
                                std::to_string(state.tie_dropped) +
                                " 个 tie 找不到同弦同品的前一音（休止/空拍/dead/跨事件），"
                                "已降为普通音"});
    }
    if (state.slide_dropped > 0) {
        build.lossy_reasons.push_back(
            {"slide_dropped", "measure " + std::to_string(state.crop.index) + ": " +
                                  std::to_string(state.slide_dropped) +
                                  " 条 pair slide 目标校验失败（缺同弦下一音/弦品不符/被休止空拍"
                                  "或同弦事件打断/和弦歧义/tie 冲突），未写出"});
    }
    if (state.pitch_mismatches > 0) {
        build.warnings.push_back("measure " + std::to_string(state.crop.index) + ": " +
                                 std::to_string(state.pitch_mismatches) +
                                 " 处 TAB 发声音高与谱面音高不一致（以 TAB 声音为准）");
    }
    if (state.staff_pitch_notes > 0) {
        build.warnings.push_back("measure " + std::to_string(state.crop.index) + ": " +
                                 std::to_string(state.staff_pitch_notes) +
                                 " 个音符来自五线谱音高（TAB 无数字）");
    }

    if (!state.placed.empty()) {
        std::vector<Beat> beats;
        beats.reserve(state.placed.size());
        int beats_ticks = 0;
        for (PlacedBeat& item : state.placed) {
            beats_ticks += item.ticks;
            beats.push_back(std::move(item.beat));
        }
        build.beats_by_display[state.crop.index] = std::move(beats);
        state.diagnostic.beats_ticks = beats_ticks;
    }
    if (!state.slurs.empty()) {
        // 事件下标 → 最终 beat 下标：placed 与 Measure.beats 同序同长，每个事件恰好落一拍。
        std::vector<int> beat_of_event(state.events.size(), -1);
        for (std::size_t beat_index = 0; beat_index < state.placed.size(); ++beat_index) {
            const int event_index = state.placed[beat_index].event_index;
            if (event_index >= 0) {
                beat_of_event[static_cast<std::size_t>(event_index)] = static_cast<int>(beat_index);
            }
        }
        std::vector<SlurSpan> spans;
        spans.reserve(state.slurs.size());
        for (const RhythmSlur& slur : state.slurs) {
            SlurSpan span;
            span.from_beat = beat_of_event[static_cast<std::size_t>(slur.from_event)];
            span.to_beat = beat_of_event[static_cast<std::size_t>(slur.to_event)];
            span.kind = slur.kind;
            spans.push_back(span);
        }
        build.slurs_by_display[state.crop.index] = std::move(spans);
    }
    build.alignment.push_back(std::move(state.diagnostic));
}

} // namespace

void build_cell_rhythm(const skeleton::MeasureCrop& crop, const measure::MeasureCell* cell,
                       const measure::StaffSymbols* symbols, const PitchContext& pitch_context,
                       const EffectiveTimeSignature& time, PreviousNotes& previous,
                       RhythmBuild& build) {
    // 拍号来自 effective_time_signature 单源（MeasureData.time → meta → 声明默认 4/4），
    // 与 assemble 写出的拍号同一口径；不读 crop.time_*，也不在这里另猜拍号。
    const int bar_ticks = bar_ticks_for_time(time);
    if (crop.multi_rest_count > 1) {
        previous.clear(); // 多小节休止里没有音，tie 链不能跨过去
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
    // staff-only 轨（无 TAB 调弦）不能消费 TAB 数字列：否则会把数字写成只有弦/品的
    // Note（缺 written_pitch），且与谱面音高无关。TAB 目标（bass/guitar 有调弦）才用列。
    const bool tab_usable =
        !pitch_context.tuning.empty() && data != nullptr && !data->abstain.has_value();
    if (symbols == nullptr && !tab_usable) {
        previous.clear();
        return; // 两方都没有：不产 beat
    }
    const measure::RestData* rests =
        cell != nullptr && cell->rests.has_value() ? &*cell->rests : nullptr;
    int slide_unmapped = 0;
    std::vector<RhythmSlur> slurs;
    std::vector<RhythmEvent> events = symbols == nullptr
                                          ? std::vector<RhythmEvent>{}
                                          : collect_events(crop, *symbols, rests, pitch_context,
                                                           bar_ticks, &slide_unmapped, &slurs);
    const std::vector<measure::TabColumn> no_columns;
    const std::vector<measure::TabColumn>& columns = tab_usable ? data->columns : no_columns;
    if (!columns.empty()) {
        // voice 目前只实现于 staff-only 路径（无 TAB 列对齐）；TAB 数字列仍按旧单声部。
        for (RhythmEvent& event : events) {
            event.voice = 0;
        }
    }
    if (events.empty() && columns.empty()) {
        previous.clear(); // 本格没有 beat，后面的音不能跨格接更早的音
        return;
    }
    const double deg = crop.deg > 0.0f ? crop.deg : 17.0;
    const double tolerance = align_tolerance(deg);
    const ColumnAlignment aligned = align_events_to_columns(crop, columns, events, tolerance);

    MeasureAlignment diagnostic;
    diagnostic.measure_index = crop.index;
    diagnostic.bar_ticks = bar_ticks;
    std::vector<PlacedBeat> placed;
    placed.reserve(events.size() + aligned.unmatched.size());
    std::vector<uint8_t> orphan_written(aligned.unmatched.size(), 0);
    CellRhythmState state{.crop = crop,
                          .columns = columns,
                          .column_x = aligned.x,
                          .events = events,
                          .slurs = slurs,
                          .columns_of_event = aligned.columns_of_event,
                          .unmatched_columns = aligned.unmatched,
                          .pitch_context = pitch_context,
                          .previous = previous,
                          .previous_notes = previous[0],
                          .diagnostic = diagnostic,
                          .placed = placed,
                          .orphan_written = orphan_written,
                          .slide_dropped = slide_unmapped};
    place_event_beats(state, tolerance);
    apply_pair_slides(state);
    finalize_cell_rhythm(state, build);
}

RhythmBuild build_rhythm(const skeleton::SkeletonResult& skeleton,
                         const std::map<int, const measure::MeasureCell*>& cells_by_index,
                         const std::vector<measure::StaffSymbols>& staff_symbols,
                         const ScoreHeader& header, const TargetStaffMeta& target_meta) {
    RhythmBuild build;
    std::map<int, const measure::StaffSymbols*> symbols_by_index;
    for (const measure::StaffSymbols& symbols : staff_symbols) {
        symbols_by_index[symbols.index] = &symbols;
    }
    // tie 链跨相邻格携带：状态是上一非休止事件的音符；休止/空拍/跳过格会清空。
    PreviousNotes previous;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto cell_it = cells_by_index.find(crop.index);
        const auto symbols_it = symbols_by_index.find(crop.index);
        const measure::StaffSymbols* symbols =
            symbols_it == symbols_by_index.end() ? nullptr : symbols_it->second;
        const measure::MeasureCell* cell =
            cell_it == cells_by_index.end() ? nullptr : cell_it->second;
        if (cell == nullptr && symbols == nullptr) {
            // 跳过的格（无 cell 且无 symbols）不能让 tie 链跨过去。
            previous.clear();
            continue;
        }
        const PitchContext pitch_context =
            pitch_context_for(skeleton.meta, header, target_meta, crop.index);
        const measure::MeasureData* data =
            cell != nullptr && cell->measure.has_value() ? &*cell->measure : nullptr;
        const EffectiveTimeSignature time =
            effective_time_signature(skeleton.meta, data, crop.index);
        build_cell_rhythm(crop, cell, symbols, pitch_context, time, previous, build);
    }
    return build;
}

RowRhythm build_staff_row_rhythm(const skeleton::SkeletonResult& skeleton,
                                 const std::map<int, const measure::StaffRowSymbols*>& rows_by_cell,
                                 const std::map<int, const measure::MeasureData*>& data_by_index,
                                 const std::map<int, RowPitchContext>& pitch_by_display) {
    RowRhythm result;
    RhythmBuild build;
    PreviousNotes previous;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto row_it = rows_by_cell.find(crop.index);
        if (row_it == rows_by_cell.end() || row_it->second == nullptr) {
            previous.clear(); // 轨道缺席/无行：tie 链不能跨过去
            continue;
        }
        const measure::StaffRowSymbols& row = *row_it->second;
        const auto data_it = data_by_index.find(crop.index);
        const measure::MeasureData* data =
            data_it == data_by_index.end() ? nullptr : data_it->second;
        const EffectiveTimeSignature time =
            effective_time_signature(skeleton.meta, data, crop.index);
        const auto pitch_it = pitch_by_display.find(crop.index);
        const RowPitchContext pitch = pitch_it == pitch_by_display.end()
                                          ? RowPitchContext{row.clef, row.key_fifths}
                                          : pitch_it->second;
        PitchContext context;
        context.clef = pitch.clef;
        context.key_fifths = pitch.key_fifths;
        context.tuning.clear();
        context.fret_count = 0;
        context.clef_transpose = 0; // 返回写谱 MIDI；sounding = written + track.transpose
        measure::MeasureCell cell;
        if (row.rests.has_value()) {
            cell.rests = *row.rests; // crop.image 帧
        }
        // symbols 是 row-local 帧，而 staff_page_x 用 crop.staff_local_box；按该行的 local_box
        // 构造行帧副本（rests 仍是 crop.image 帧，不受影响）。
        skeleton::MeasureCrop row_crop = crop;
        if (row.row_index >= 0 && static_cast<std::size_t>(row.row_index) < crop.rows.size()) {
            row_crop.staff_local_box = crop.rows[static_cast<std::size_t>(row.row_index)].local_box;
        }
        build_cell_rhythm(row_crop, &cell, &row.symbols, context, time, previous, build);
    }
    result.beats_by_display = std::move(build.beats_by_display);
    result.slurs_by_display = std::move(build.slurs_by_display);
    return result;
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
        if (change.measure <= 0) {
            continue;
        }
        if (change.measure > display_index) {
            break;
        }
        key = change;
    }
    return key;
}

skeleton::Clef effective_clef(const skeleton::ScoreMeta& meta, int display_index) {
    skeleton::Clef clef = meta.clef;
    for (const skeleton::ClefChange& change : meta.clef_changes) {
        if (change.measure > 0 && change.measure <= display_index) {
            clef = change.clef;
        }
    }
    return clef;
}

} // namespace aiaomr::assemble::detail
