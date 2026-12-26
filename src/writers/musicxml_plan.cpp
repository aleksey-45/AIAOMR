#include "musicxml_plan.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

// MusicXML 写前规划/诊断：不接触 XML/时间游标。与 assemble::validate_score 的故意差异：
// 非法 slur 按 lossy 跳过（不 E_WRITE；task-3 要求并由 musicxml_test 锁定）；缺席小节写整小节
// 休止（validate_score 对 target 缺席报 error）；空小节按 track-measure（全部 staff 无 beat）
// 计，单 staff 空只 warning；声部不限 0..1；key/clef 未知由写层按实际值写并记 warning/lossy。
// 因此这里不复用 validate_score。

namespace aiaomr::writers::detail {
namespace {

bool is_start_navigation(skeleton::NavigationKind kind) {
    return kind == skeleton::NavigationKind::kSegno || kind == skeleton::NavigationKind::kCoda;
}

// repeat_alternative 是 pass 位掩码（bit0 = pass 1）；输出 MusicXML ending number（"1" / "1,2"）。
std::string ending_number(int mask, bool& invalid) {
    if (mask < 0 || (mask & ~0xFF) != 0) {
        invalid = true;
        return {};
    }
    std::string number;
    for (int pass = 1; pass <= 8; ++pass) {
        if ((mask & (1 << (pass - 1))) == 0)
            continue;
        if (!number.empty())
            number += ",";
        number += std::to_string(pass);
    }
    return number;
}

} // namespace

std::string join(const std::vector<std::string>& items) {
    std::string text;
    for (const std::string& item : items) {
        if (!text.empty())
            text += "; ";
        text += item;
    }
    return text;
}

std::string join_codes(const std::vector<assemble::LossyReason>& reasons) {
    std::string text;
    for (const assemble::LossyReason& reason : reasons) {
        if (!text.empty())
            text += "; ";
        text += reason.code + ": " + reason.message;
    }
    return text;
}

int duration_ticks(assemble::DurationValue value, bool dotted) {
    const int base = 3840 / static_cast<int>(value);
    return dotted ? base * 3 / 2 : base;
}

// 拍号 -> 小节 tick（与 assemble 的 measure_ticks 同式）；非法拍号按 1 兜底，不在此校验。
int bar_ticks(const assemble::Measure& measure) {
    return kDivisions * 4 / std::max(1, measure.time_beat_type) * std::max(1, measure.time_beats);
}

bool slur_in_range(const assemble::SlurSpan& span, std::size_t beat_count) {
    return span.from_beat >= 0 && span.to_beat >= 0 && span.from_beat < span.to_beat &&
           static_cast<std::size_t>(span.to_beat) < beat_count;
}

int measure_source_key(const assemble::Measure& measure) {
    return measure.source_index > 0 ? measure.source_index : measure.index;
}

// 结构记号按显示格（source_index）去重：多小节休止展开出的同一 source_index 物理小节只在
// 首/末物理小节写 repeat_open / repeat_close / barline / ending 端点 / 导航，避免重复。
StructurePlan build_structure_plan(const assemble::ScoreDocument& document) {
    StructurePlan plan;
    const std::size_t count = document.measures.size();
    plan.measures.resize(count);
    plan.tempo = document.header.tempo;
    plan.has_tempo = plan.tempo > 0;
    if (count == 0)
        return plan;
    std::vector<uint8_t> first_of_source(count, 1);
    std::vector<uint8_t> last_of_source(count, 1);
    for (std::size_t i = 0; i < count; ++i) {
        const int key = measure_source_key(document.measures[i]);
        first_of_source[i] = i == 0 || key != measure_source_key(document.measures[i - 1]);
        last_of_source[i] = i + 1 == count || key != measure_source_key(document.measures[i + 1]);
    }
    // ending：连续相同 pass 掩码的物理小节视为一段（ending number 直接来自掩码，不编造范围）；
    // 前一小节以反复结束收口时强制断段（相邻的下一段 ending 属于下一遍）。
    struct EndingRun {
        std::string number;
        std::size_t from{0};
        std::size_t to{0};
    };
    std::optional<EndingRun> ending_run;
    const auto close_ending = [&]() {
        if (!ending_run.has_value())
            return;
        plan.measures[ending_run->from].ending_start = ending_run->number;
        plan.measures[ending_run->to].ending_stop = ending_run->number;
        ending_run.reset();
    };
    for (std::size_t i = 0; i < count; ++i) {
        const assemble::Measure& measure = document.measures[i];
        std::string number;
        if (measure.repeat_alternative != 0) {
            bool invalid = false;
            number = ending_number(measure.repeat_alternative, invalid);
            if (invalid)
                ++plan.invalid_ending_bits;
        }
        if (number.empty()) {
            close_ending();
            continue;
        }
        const bool previous_repeat_end = i > 0 && document.measures[i - 1].repeat_close >= 2;
        if (ending_run.has_value() && ending_run->number == number && !previous_repeat_end) {
            ending_run->to = i;
        } else {
            close_ending();
            ending_run = EndingRun{number, i, i};
        }
    }
    close_ending();
    for (std::size_t i = 0; i < count; ++i) {
        const assemble::Measure& measure = document.measures[i];
        MeasureMarks& marks = plan.measures[i];
        if (measure.repeat_close != -1 && measure.repeat_close < 2)
            ++plan.invalid_repeat_close;
        marks.repeat_open = measure.repeat_open && first_of_source[i];
        if (last_of_source[i]) {
            marks.repeat_close = measure.repeat_close >= 2 ? measure.repeat_close : -1;
            marks.barline = measure.barline;
        }
    }
    // 导航：measure 是显示格 index；映射到该显示格的首个物理小节（多小节展开只写一次）。
    std::map<int, std::size_t> first_measure_by_source;
    for (std::size_t i = 0; i < count; ++i) {
        first_measure_by_source.emplace(measure_source_key(document.measures[i]), i);
    }
    for (const skeleton::NavigationMark& mark : document.navigations) {
        const auto found = first_measure_by_source.find(mark.measure);
        if (found == first_measure_by_source.end()) {
            ++plan.unrepresented_navigations;
            continue;
        }
        if (is_start_navigation(mark.kind)) {
            plan.measures[found->second].nav_start.push_back(mark);
        } else {
            plan.measures[found->second].nav_end.push_back(mark);
        }
    }
    return plan;
}

namespace {

// slide 配对键：TAB/有弦位按弦号，pitched-only 按写谱 MIDI（与 assemble apply_pair_slides
// 同口径）。
struct SlideKey {
    bool tab{false};
    int value{0};
    bool operator==(const SlideKey& other) const = default;
};

std::optional<SlideKey> slide_key(const assemble::Note& note) {
    if (note.tab.has_value()) {
        return SlideKey{true, note.tab->string};
    }
    if (note.string > 0) {
        return SlideKey{true, note.string};
    }
    if (note.written_pitch.has_value()) {
        return SlideKey{false, note.written_pitch->midi};
    }
    return std::nullopt;
}

bool is_pair_slide(assemble::SlideKind kind) {
    return kind == assemble::SlideKind::kShiftSlideTo ||
           kind == assemble::SlideKind::kLegatoSlideTo;
}

bool is_out_slide(assemble::SlideKind kind) {
    return kind == assemble::SlideKind::kOutDownwards || kind == assemble::SlideKind::kOutUpwards;
}

} // namespace

SlideLayout build_part_slides(const assemble::Track& track, std::size_t measure_count) {
    SlideLayout layout;
    const std::size_t staff_count = track.staves.size();
    layout.slides.assign(measure_count, std::vector<MeasureSlides>(staff_count));
    struct Position {
        std::size_t measure{0};
        std::size_t beat{0};
    };
    int next_number = 1;
    for (std::size_t staff_index = 0; staff_index < staff_count; ++staff_index) {
        std::vector<Position> positions;
        for (std::size_t measure_index = 0; measure_index < measure_count; ++measure_index) {
            const assemble::TrackMeasure& track_measure = track.measures[measure_index];
            if (!track_measure.present || staff_index >= track_measure.staves.size()) {
                continue;
            }
            const assemble::StaffMeasure& content = track_measure.staves[staff_index];
            MeasureSlides& measure_slides = layout.slides[measure_index][staff_index];
            measure_slides.assign(content.beats.size(), {});
            for (std::size_t beat_index = 0; beat_index < content.beats.size(); ++beat_index) {
                measure_slides[beat_index].assign(content.beats[beat_index].notes.size(), {});
                positions.push_back(Position{measure_index, beat_index});
            }
        }
        const auto beat_at = [&](const Position& position) -> const assemble::Beat& {
            return track.measures[position.measure].staves[staff_index].beats[position.beat];
        };
        for (std::size_t index = 0; index < positions.size(); ++index) {
            const assemble::Beat& beat = beat_at(positions[index]);
            if (beat.kind != assemble::BeatKind::kNormal) {
                continue;
            }
            for (std::size_t note_index = 0; note_index < beat.notes.size(); ++note_index) {
                const assemble::Note& note = beat.notes[note_index];
                NoteSlideFlags& flags = layout.slides[positions[index].measure][staff_index]
                                                     [positions[index].beat][note_index];
                for (const assemble::SlideKind kind : note.slides) {
                    if (!is_pair_slide(kind)) {
                        // 单侧 in/out：方向（down/up、from below/above）MusicXML 无法表达。
                        if (is_out_slide(kind)) {
                            flags.starts.push_back(next_number++);
                        } else {
                            flags.stops.push_back(next_number++);
                        }
                        ++layout.direction_dropped;
                        continue;
                    }
                    const std::optional<SlideKey> key = slide_key(note);
                    std::optional<std::pair<Position, std::size_t>> destination;
                    if (key.has_value()) {
                        for (std::size_t next = index + 1; next < positions.size(); ++next) {
                            const assemble::Beat& between = beat_at(positions[next]);
                            if (between.kind != assemble::BeatKind::kNormal) {
                                break; // 休止/空拍打断
                            }
                            int match = -1;
                            int matches = 0;
                            for (std::size_t other = 0; other < between.notes.size(); ++other) {
                                const std::optional<SlideKey> other_key =
                                    slide_key(between.notes[other]);
                                if (other_key.has_value() && *other_key == *key) {
                                    ++matches;
                                    match = static_cast<int>(other);
                                }
                            }
                            if (matches == 0) {
                                continue;
                            }
                            if (matches == 1 &&
                                between.notes[static_cast<std::size_t>(match)].kind ==
                                    assemble::NoteKind::kNormal) {
                                destination = std::pair<Position, std::size_t>{
                                    positions[next], static_cast<std::size_t>(match)};
                            }
                            break; // 同键多音（歧义）或后继非普通音：不是合法目标
                        }
                    }
                    if (!destination.has_value()) {
                        ++layout.unmatched_pairs;
                        continue;
                    }
                    const int number = next_number++;
                    flags.starts.push_back(number);
                    layout
                        .slides[destination->first.measure][staff_index][destination->first.beat]
                               [destination->second]
                        .stops.push_back(number);
                    ++layout.kind_merged;
                }
            }
        }
    }
    return layout;
}

namespace {

struct TiePreviousNote {
    std::size_t measure{0};
    std::size_t staff{0};
    std::size_t beat{0};
    std::size_t note{0};
    int pitch{-1};
};

} // namespace

TieLayout build_part_ties(const assemble::Track& track, std::size_t measure_count) {
    TieLayout layout;
    layout.ties.resize(measure_count);
    const std::size_t staff_count = track.staves.size();
    std::vector<std::map<int, std::vector<TiePreviousNote>>> previous(staff_count);
    for (std::size_t measure_index = 0; measure_index < measure_count; ++measure_index) {
        if (measure_index >= track.measures.size()) {
            break; // 诊断路径可能遇到 measures 数量不符的文档：越界前停手，错误由诊断报。
        }
        const assemble::TrackMeasure& track_measure = track.measures[measure_index];
        if (!track_measure.present) {
            for (auto& staff_previous : previous) {
                staff_previous.clear();
            }
            continue;
        }
        layout.ties[measure_index].resize(staff_count);
        for (std::size_t staff_index = 0; staff_index < staff_count; ++staff_index) {
            if (staff_index >= track_measure.staves.size()) {
                continue;
            }
            const assemble::StaffMeasure& content = track_measure.staves[staff_index];
            if (content.beats.empty()) {
                previous[staff_index].clear();
                continue;
            }
            MeasureTies& measure_ties = layout.ties[measure_index][staff_index];
            measure_ties.resize(content.beats.size());
            for (std::size_t beat_index = 0; beat_index < content.beats.size(); ++beat_index) {
                const assemble::Beat& beat = content.beats[beat_index];
                std::vector<NoteTieFlags>& beat_ties = measure_ties[beat_index];
                beat_ties.resize(beat.notes.size());
                const int voice = beat.voice;
                if (beat.kind != assemble::BeatKind::kNormal) {
                    previous[staff_index].erase(voice);
                    continue;
                }
                std::vector<TiePreviousNote> current;
                for (std::size_t note_index = 0; note_index < beat.notes.size(); ++note_index) {
                    const assemble::Note& note = beat.notes[note_index];
                    const int pitch =
                        note.written_pitch.has_value() ? note.written_pitch->midi : -1;
                    if (note.kind == assemble::NoteKind::kTie) {
                        bool matched = false;
                        const auto found = previous[staff_index].find(voice);
                        if (found != previous[staff_index].end()) {
                            for (const TiePreviousNote& prior : found->second) {
                                if (prior.pitch == pitch) {
                                    layout.ties[prior.measure][prior.staff][prior.beat][prior.note]
                                        .start = true;
                                    beat_ties[note_index].stop = true;
                                    matched = true;
                                    break;
                                }
                            }
                        }
                        if (!matched) {
                            ++layout.unmatched;
                        }
                    }
                    current.push_back(
                        TiePreviousNote{measure_index, staff_index, beat_index, note_index, pitch});
                }
                previous[staff_index][voice] = std::move(current);
            }
        }
    }
    return layout;
}

// 写出前校验/诊断：只覆盖 MusicXML 实际消费的内容。非法 slur 按 lossy 跳过（不阻断写出），
// 其余模型不变量错误（缺 written_pitch、normal 无音符、rest/empty 带音符等）fail loud。
Diagnostics collect_diagnostics(const assemble::ScoreDocument& document,
                                const std::vector<const assemble::Track*>& selected,
                                const StructurePlan& plan) {
    Diagnostics diagnostics;
    int empty_measures = 0, empty_staff_measures = 0, invalid_slurs = 0;
    int duration_mismatch_measures = 0, duration_gap_measures = 0, duration_overflow_measures = 0;
    int unknown_keys = 0, unknown_clefs = 0;
    if (document.measures.empty())
        diagnostics.errors.push_back("measures 为空");
    for (const assemble::Track* track : selected) {
        const std::string track_prefix = "track '" + track->header.id + "'";
        const std::size_t staff_count = track->staves.size();
        if (staff_count == 0) {
            diagnostics.errors.push_back(track_prefix + ": staves 为空");
            continue;
        }
        if (track->measures.size() != document.measures.size()) {
            diagnostics.errors.push_back(
                track_prefix + ": measures 数量 " + std::to_string(track->measures.size()) +
                " != 共享小节数 " + std::to_string(document.measures.size()));
            continue;
        }
        for (std::size_t measure_index = 0; measure_index < document.measures.size();
             ++measure_index) {
            const assemble::Measure& measure = document.measures[measure_index];
            const int number = static_cast<int>(measure_index) + 1;
            const std::string measure_where = track_prefix + " measure " + std::to_string(number);
            const assemble::TrackMeasure& track_measure = track->measures[measure_index];
            if (!track_measure.present) {
                if (!track_measure.staves.empty())
                    diagnostics.errors.push_back(measure_where + ": 缺席小节不应带 staves");
                continue;
            }
            if (track_measure.staves.size() != staff_count) {
                diagnostics.errors.push_back(measure_where + ": present 小节的 staves 数量 " +
                                             std::to_string(track_measure.staves.size()) +
                                             " != " + std::to_string(staff_count));
                continue;
            }
            bool all_empty = true;
            for (const assemble::StaffMeasure& content : track_measure.staves) {
                if (!content.beats.empty()) {
                    all_empty = false;
                    break;
                }
            }
            if (all_empty) {
                ++empty_measures;
                diagnostics.warnings.push_back(measure_where + ": 没有 beat（空小节）");
            }
            bool mismatch = false;
            bool gap = false;
            bool overflow = false;
            for (std::size_t staff_index = 0; staff_index < staff_count; ++staff_index) {
                const assemble::StaffMeasure& content = track_measure.staves[staff_index];
                const std::string where =
                    track_prefix +
                    (staff_count > 1 ? " staff " + std::to_string(staff_index) : "") + " measure " +
                    std::to_string(number);
                if (!content.key.has_value())
                    ++unknown_keys;
                if (content.clef == skeleton::Clef::kUnknown)
                    ++unknown_clefs;
                for (const assemble::SlurSpan& span : content.slurs) {
                    if (slur_in_range(span, content.beats.size()))
                        continue;
                    ++invalid_slurs;
                    diagnostics.warnings.push_back(
                        where + ": slur 范围非法（from_beat=" + std::to_string(span.from_beat) +
                        ", to_beat=" + std::to_string(span.to_beat) +
                        "，beats=" + std::to_string(content.beats.size()) + "），已跳过");
                }
                if (content.beats.empty()) {
                    if (!all_empty)
                        ++empty_staff_measures;
                    continue;
                }
                std::map<int, int> voice_ticks;
                for (std::size_t beat_index = 0; beat_index < content.beats.size(); ++beat_index) {
                    const assemble::Beat& beat = content.beats[beat_index];
                    const std::string beat_where =
                        where + " beat " + std::to_string(beat_index + 1);
                    voice_ticks[beat.voice] += duration_ticks(beat.duration, beat.dotted);
                    if (beat.kind == assemble::BeatKind::kRest) {
                        if (!beat.notes.empty())
                            diagnostics.errors.push_back(beat_where + ": rest beat 不应带音符");
                        continue;
                    }
                    if (beat.kind == assemble::BeatKind::kEmpty) {
                        ++diagnostics.incomplete_beats;
                        if (!beat.notes.empty())
                            diagnostics.errors.push_back(beat_where + ": empty beat 不应带音符");
                        if (beat.text.empty()) {
                            diagnostics.warnings.push_back(beat_where +
                                                           ": 空占位 beat 没有 text 标记");
                        } else {
                            diagnostics.warnings.push_back(beat_where + ": 空占位 beat（" +
                                                           beat.text + "）");
                        }
                        continue;
                    }
                    if (beat.notes.empty())
                        diagnostics.errors.push_back(beat_where + ": normal beat 没有音符");
                    if (!beat.text.empty()) {
                        diagnostics.warnings.push_back(beat_where + ": beat text 标记（" +
                                                       beat.text + "）");
                    }
                    for (std::size_t note_index = 0; note_index < beat.notes.size(); ++note_index) {
                        const assemble::Note& note = beat.notes[note_index];
                        const std::string note_where =
                            beat_where + " note " + std::to_string(note_index + 1);
                        if (!note.written_pitch.has_value()) {
                            diagnostics.errors.push_back(
                                note_where + ": 缺 written_pitch（MusicXML 不编造音高）");
                        } else if (!common::pitch_valid(*note.written_pitch)) {
                            diagnostics.errors.push_back(note_where + ": written_pitch 非法");
                        } else if (note.written_pitch->octave < 0 ||
                                   note.written_pitch->octave > 9) {
                            // pitch_valid 只管 midi 0..127；MusicXML XSD 的 <octave> 限 0..9
                            // （如 pitch_from_midi(12, 7) 的 B#-1），越界必须 fail loud。
                            diagnostics.errors.push_back(
                                note_where + ": written_pitch 八度 " +
                                std::to_string(note.written_pitch->octave) +
                                " 越界（MusicXML 限 0..9）");
                        }
                    }
                }
                const int ticks = bar_ticks(measure);
                for (const auto& [voice, total] : voice_ticks) {
                    if (total == ticks)
                        continue;
                    mismatch = true;
                    gap = gap || total < ticks;
                    overflow = overflow || total > ticks;
                    diagnostics.warnings.push_back(where + ": voice " + std::to_string(voice) +
                                                   " 时值合计 " + std::to_string(total) +
                                                   " != " + std::to_string(ticks));
                }
            }
            if (mismatch)
                ++duration_mismatch_measures;
            if (gap)
                ++duration_gap_measures;
            if (overflow)
                ++duration_overflow_measures;
        }
        // 滑音：pair 找不到合法后继是有损（strict 拒绝）；legato/shift 与单侧方向只记 warning。
        const SlideLayout slides = build_part_slides(*track, document.measures.size());
        if (slides.unmatched_pairs > 0) {
            const std::string message =
                track_prefix +
                ": pair 滑音找不到合法后继音（中间夹休止/空拍/同键音或后继非普通音），未写出（" +
                std::to_string(slides.unmatched_pairs) + " 个）";
            diagnostics.warnings.push_back(message);
            diagnostics.lossy_reasons.push_back(assemble::LossyReason{"slide_unmatched", message});
        }
        if (slides.kind_merged > 0) {
            diagnostics.warnings.push_back(track_prefix + ": legato/shift 滑音统一写 <slide>（" +
                                           std::to_string(slides.kind_merged) + " 处）");
        }
        if (slides.direction_dropped > 0) {
            diagnostics.warnings.push_back(track_prefix +
                                           ": 单侧滑音方向（in/out）MusicXML 无法表达（" +
                                           std::to_string(slides.direction_dropped) + " 处）");
        }
        // tie 找不到前驱：写不出 tie 标记，属于有损（与 GP7 的 tie_unmatched 同口径）。
        const TieLayout ties = build_part_ties(*track, document.measures.size());
        if (ties.unmatched > 0) {
            const std::string message = track_prefix +
                                        ": tie 延续音找不到紧邻前拍同音高起点，未写 tie（" +
                                        std::to_string(ties.unmatched) + " 个）";
            diagnostics.warnings.push_back(message);
            diagnostics.lossy_reasons.push_back(assemble::LossyReason{"tie_unmatched", message});
        }
    }
    if (empty_measures > 0) {
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{
            "empty_measure",
            std::to_string(empty_measures) + " 个小节没有 beat（空小节），文件可打开但需人工补"});
    }
    if (diagnostics.incomplete_beats > 0) {
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{
            "incomplete_beat", std::to_string(diagnostics.incomplete_beats) +
                                   " 个 beat 未读出（kEmpty 占位），未猜音符/休止"});
    }
    if (invalid_slurs > 0) {
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{
            "slur_out_of_range",
            std::to_string(invalid_slurs) + " 个 slur 端点越界或倒序，已跳过未写出"});
    }
    if (duration_mismatch_measures > 0) {
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{
            "duration_sum_mismatch",
            std::to_string(duration_mismatch_measures) + " 个小节的时值合计与拍号不符"});
    }
    if (duration_gap_measures > 0) {
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{
            "duration_gap", std::to_string(duration_gap_measures) +
                                " 个小节的 beat 合计少于拍号，末尾缺时值（未补猜）"});
    }
    if (duration_overflow_measures > 0) {
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{
            "duration_overflow", std::to_string(duration_overflow_measures) +
                                     " 个小节的 beat 合计超过拍号（未截断，优先查检测重复）"});
    }
    if (unknown_keys > 0) {
        const std::string message =
            "写谱 key 有 " + std::to_string(unknown_keys) +
            " 处未知（所选轨 staff_measure.key 缺失），未写 <key>（读取器按 C 大调/上一调号解释）";
        diagnostics.warnings.push_back(message);
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{"key_unknown", message});
    }
    if (unknown_clefs > 0) {
        diagnostics.warnings.push_back("谱号未知 " + std::to_string(unknown_clefs) +
                                       " 处，未写 <clef>（读取器按默认谱号解释）");
    }
    if (empty_staff_measures > 0) {
        diagnostics.warnings.push_back(
            std::to_string(empty_staff_measures) +
            " 个 staff 小节没有 beat（同小节其它 staff 有内容），写整小节休止");
    }
    if (!plan.has_tempo)
        diagnostics.warnings.push_back("tempo <= 0，未写速度标记");
    if (plan.invalid_ending_bits > 0) {
        const std::string message = "ending 掩码含无效 pass 位（>8），已忽略（" +
                                    std::to_string(plan.invalid_ending_bits) + " 处）";
        diagnostics.warnings.push_back(message);
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{"ending_unrepresented", message});
    }
    if (plan.invalid_repeat_close > 0) {
        const std::string message = "repeat_close 值非法（应 -1 或 >=2），未写反复结束（" +
                                    std::to_string(plan.invalid_repeat_close) + " 处）";
        diagnostics.warnings.push_back(message);
        diagnostics.lossy_reasons.push_back(assemble::LossyReason{"repeat_invalid", message});
    }
    if (plan.unrepresented_navigations > 0) {
        const std::string message = "导航记号找不到对应物理小节，未写出（" +
                                    std::to_string(plan.unrepresented_navigations) + " 处）";
        diagnostics.warnings.push_back(message);
        diagnostics.lossy_reasons.push_back(
            assemble::LossyReason{"navigation_out_of_range", message});
    }
    return diagnostics;
}

} // namespace aiaomr::writers::detail
