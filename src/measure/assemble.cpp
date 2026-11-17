#include "assemble.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace aiaomr::measure::detail {
namespace {

constexpr const char* kBarMismatch = "bar_duration_mismatch";
constexpr const char* kDuplicateString = "duplicate_string";
constexpr const char* kFretOutOfRange = "fret_out_of_range";
constexpr const char* kAlignConflict = "align_conflict";

// 证据 label 在装配时一次生成：dump/review 只画不重扫（避免两份识别逻辑）。
void label_evidence(std::vector<Evidence>& evidence) {
    for (Evidence& item : evidence) {
        item.label = item.kind + " " + std::to_string(item.box.x);
    }
}

// 本小节内同弦同品的上一个音（tie_out 回填目标）；没有 = 跨小节 tie，保持 tie_in。
Note* previous_pitch(std::vector<Beat>& beats, int string, int fret) {
    for (auto beat = beats.rbegin(); beat != beats.rend(); ++beat) {
        for (auto note = beat->notes.rbegin(); note != beat->notes.rend(); ++note) {
            if (note->string == string && note->fret == fret) {
                return &*note;
            }
        }
    }
    return nullptr;
}

}  // namespace

AssembleResult assemble_measure(const std::vector<AlignedOnset>& onsets,
                                std::vector<Evidence> rhythm_evidence,
                                const MeasureContext& context,
                                const MeasureThresholds& thresholds) {
    AssembleResult result;
    label_evidence(rhythm_evidence);
    result.evidence = std::move(rhythm_evidence);

    int total_ticks = 0;
    for (const AlignedOnset& onset : onsets) {
        total_ticks += onset.event->duration_ticks;
    }
    const int bar_ticks = context.beats_per_measure * context.ticks_per_beat;
    if (total_ticks != bar_ticks) {
        result.abstain = kBarMismatch;
        result.detail =
            "sum=" + std::to_string(total_ticks) + " expected=" + std::to_string(bar_ticks);
        return result;
    }

    for (const AlignedOnset& onset : onsets) {
        const RhythmEvent& event = *onset.event;
        Beat beat;
        beat.tick = event.onset_tick;
        beat.duration_ticks = event.duration_ticks;
        beat.rest = event.rest;
        if (beat.rest) {
            result.beats.push_back(std::move(beat));
            continue;
        }
        if (onset.blocks.empty()) {
            // align 已确认：连音延续（staff tie 弧），音高/弦号沿用前一个音，TAB 无新数字。
            if (result.beats.empty() || result.beats.back().rest ||
                result.beats.back().notes.size() != 1) {
                result.abstain = kAlignConflict;  // 防御：align 只放行前音唯一的连音
                result.detail = "tied continuation without single previous note";
                return result;
            }
            Note note = result.beats.back().notes.front();
            note.tick = beat.tick;
            note.duration_ticks = beat.duration_ticks;
            note.tie_in = true;
            note.tie_out = false;
            result.beats.back().notes.front().tie_out = true;
            beat.notes.push_back(note);
            result.beats.push_back(std::move(beat));
            continue;
        }
        for (const TabBlock* block : onset.blocks) {
            if (block->value < 0 || block->value > thresholds.assemble.max_fret) {
                result.abstain = kFretOutOfRange;
                result.detail = "string=" + std::to_string(block->string) +
                                " fret=" + std::to_string(block->value);
                return result;
            }
            for (const Note& note : beat.notes) {
                if (note.string == block->string) {
                    result.abstain = kDuplicateString;
                    result.detail = "tick=" + std::to_string(beat.tick) +
                                    " string=" + std::to_string(block->string);
                    return result;
                }
            }
            Note note;
            note.tick = beat.tick;
            note.duration_ticks = beat.duration_ticks;
            note.string = block->string;
            note.fret = block->value;
            note.tie_in = block->tied;
            if (note.tie_in) {
                if (Note* previous = previous_pitch(result.beats, note.string, note.fret)) {
                    previous->tie_out = true;
                }
            }
            beat.notes.push_back(note);
        }
        // 弦 1 = 最低音弦：同 onset 的 Note 按弦号升序，输出稳定可 diff。
        std::sort(beat.notes.begin(), beat.notes.end(),
                  [](const Note& left, const Note& right) { return left.string < right.string; });
        result.beats.push_back(std::move(beat));
    }
    return result;
}

}  // namespace aiaomr::measure::detail
