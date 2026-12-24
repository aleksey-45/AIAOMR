#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/writers/api.hpp"
#include "track_select.hpp"

namespace aiaomr::writers {
namespace {

constexpr int kDivisions = 960;
constexpr int kDefaultVoiceStride = 4; // 每 staff 预留 4 个 voice 编号（1..4、5..8、…）

struct NoteTieFlags {
    bool start{false};
    bool stop{false};
};

using MeasureTies = std::vector<std::vector<NoteTieFlags>>; // [beat][note] in staff_measure.beats
using PartTies = std::vector<std::vector<MeasureTies>>;     // [measure][staff][beat][note]

struct MeasureSlurs {
    std::vector<std::vector<int>> starts;
    std::vector<std::vector<int>> stops;
};

struct TiePreviousNote {
    std::size_t measure{0};
    std::size_t staff{0};
    std::size_t beat{0};
    std::size_t note{0};
    int pitch{-1};
};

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

std::string xml_escape(std::string_view text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        case '\'':
            out += "&apos;";
            break;
        default:
            out += c;
        }
    }
    return out;
}

int duration_ticks(assemble::DurationValue value, bool dotted) {
    const int base = 3840 / static_cast<int>(value);
    return dotted ? base * 3 / 2 : base;
}

// 拍号 -> 小节 tick（与 assemble 的 measure_ticks 同式）；非法拍号按 1 兜底，不在此校验。
int bar_ticks(const assemble::Measure& measure) {
    return kDivisions * 4 / std::max(1, measure.time_beat_type) * std::max(1, measure.time_beats);
}

const char* duration_type(assemble::DurationValue value) {
    switch (value) {
    case assemble::DurationValue::kWhole:
        return "whole";
    case assemble::DurationValue::kHalf:
        return "half";
    case assemble::DurationValue::kQuarter:
        return "quarter";
    case assemble::DurationValue::kEighth:
        return "eighth";
    case assemble::DurationValue::kSixteenth:
        return "16th";
    case assemble::DurationValue::kThirtySecond:
        return "32nd";
    case assemble::DurationValue::kSixtyFourth:
        return "64th";
    }
    return "quarter";
}

bool slur_in_range(const assemble::SlurSpan& span, std::size_t beat_count) {
    return span.from_beat >= 0 && span.to_beat >= 0 && span.from_beat < span.to_beat &&
           static_cast<std::size_t>(span.to_beat) < beat_count;
}

int measure_source_key(const assemble::Measure& measure) {
    return measure.source_index > 0 ? measure.source_index : measure.index;
}

bool is_start_navigation(skeleton::NavigationKind kind) {
    return kind == skeleton::NavigationKind::kSegno || kind == skeleton::NavigationKind::kCoda;
}

// repeat_alternative 是 pass 位掩码（bit0 = pass 1）；输出 MusicXML ending number（"1" / "1,2"）。
std::string ending_number(int mask, bool& invalid) {
    if (mask < 0 || (mask & ~0xFF) != 0) {
        invalid = true;
        if (mask < 0)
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
    std::vector<bool> first_of_source(count, true);
    std::vector<bool> last_of_source(count, true);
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

void write_rest(std::ostringstream& out, const assemble::Beat& beat, int voice, int staff) {
    out << "<note><rest/><duration>" << duration_ticks(beat.duration, beat.dotted)
        << "</duration><voice>" << voice << "</voice><type>" << duration_type(beat.duration)
        << "</type>";
    if (beat.dotted)
        out << "<dot/>";
    if (staff > 0)
        out << "<staff>" << staff << "</staff>";
    out << "</note>\n";
}

// 整小节休止：duration 必须是该小节拍号对应的完整 tick（不能固定写全音符 3840）。
void write_whole_bar_rest(std::ostringstream& out, int ticks, int voice, int staff) {
    out << "<note><rest measure=\"yes\"/><duration>" << ticks << "</duration><voice>" << voice
        << "</voice><type>whole</type>";
    if (staff > 0)
        out << "<staff>" << staff << "</staff>";
    out << "</note>\n";
}

void write_beat_text(std::ostringstream& out, std::string_view text, int staff) {
    out << "<direction placement=\"above\"><direction-type><words>" << xml_escape(text)
        << "</words></direction-type>";
    if (staff > 0)
        out << "<staff>" << staff << "</staff>";
    out << "</direction>\n";
}

void write_forward(std::ostringstream& out, int ticks, int voice, int staff) {
    out << "<forward><duration>" << ticks << "</duration><voice>" << voice << "</voice>";
    if (staff > 0)
        out << "<staff>" << staff << "</staff>";
    out << "</forward>\n";
}

void write_backup(std::ostringstream& out, int ticks) {
    out << "<backup><duration>" << ticks << "</duration></backup>\n";
}

void write_key(std::ostringstream& out, const assemble::KeySignature& key, int number) {
    out << "<key";
    if (number > 0)
        out << " number=\"" << number << "\"";
    out << "><fifths>" << key.fifths << "</fifths><mode>" << (key.major ? "major" : "minor")
        << "</mode></key>";
}

void write_clef(std::ostringstream& out, skeleton::Clef clef, int number) {
    const char* sign = nullptr;
    int line = 0;
    if (clef == skeleton::Clef::kTreble) {
        sign = "G";
        line = 2;
    } else if (clef == skeleton::Clef::kBass) {
        sign = "F";
        line = 4;
    }
    if (sign == nullptr)
        return;
    out << "<clef";
    if (number > 0)
        out << " number=\"" << number << "\"";
    out << "><sign>" << sign << "</sign><line>" << line << "</line></clef>";
}

// 每小节写 attributes：单谱表保持原有无 number 形式；多谱表逐 staff 写 number 的 key/clef，
// 首小节写 <staves>N</staves>。key/clef 取该小节生效值（缺席小节用 Staff 初始 + 变化推算）。
void write_attributes(std::ostringstream& out, const assemble::Track& track,
                      const std::vector<const assemble::StaffMeasure*>& staff_measures,
                      const assemble::Measure& measure, bool first_measure) {
    const std::size_t staff_count = staff_measures.size();
    out << "<attributes><divisions>" << kDivisions << "</divisions>";
    if (staff_count == 1) {
        if (staff_measures[0]->key.has_value())
            write_key(out, *staff_measures[0]->key, 0);
    } else {
        for (std::size_t s = 0; s < staff_count; ++s) {
            if (staff_measures[s]->key.has_value())
                write_key(out, *staff_measures[s]->key, static_cast<int>(s) + 1);
        }
    }
    out << "<time><beats>" << measure.time_beats << "</beats><beat-type>" << measure.time_beat_type
        << "</beat-type></time>";
    if (first_measure && staff_count > 1)
        out << "<staves>" << staff_count << "</staves>";
    if (staff_count == 1) {
        write_clef(out, staff_measures[0]->clef, 0);
    } else {
        for (std::size_t s = 0; s < staff_count; ++s) {
            write_clef(out, staff_measures[s]->clef, static_cast<int>(s) + 1);
        }
    }
    if (first_measure && track.header.transpose_semitones != 0) {
        out << "<transpose><chromatic>" << track.header.transpose_semitones
            << "</chromatic></transpose>";
    }
    out << "</attributes>\n";
}

void write_left_barline(std::ostringstream& out, const MeasureMarks& marks) {
    if (!marks.repeat_open && marks.ending_start.empty())
        return;
    out << "<barline location=\"left\">";
    if (marks.repeat_open)
        out << "<bar-style>heavy-light</bar-style>";
    if (!marks.ending_start.empty())
        out << "<ending number=\"" << marks.ending_start << "\" type=\"start\"/>";
    if (marks.repeat_open)
        out << "<repeat direction=\"forward\"/>";
    out << "</barline>\n";
}

void write_right_barline(std::ostringstream& out, const MeasureMarks& marks) {
    const bool repeat_end = marks.repeat_close >= 2;
    const bool has_ending = !marks.ending_stop.empty();
    if (!repeat_end && !has_ending && marks.barline == assemble::BarlineStyle::kSingle)
        return;
    out << "<barline location=\"right\">";
    if (repeat_end || marks.barline == assemble::BarlineStyle::kFinal) {
        out << "<bar-style>light-heavy</bar-style>";
    } else if (marks.barline == assemble::BarlineStyle::kDouble) {
        out << "<bar-style>light-light</bar-style>";
    }
    if (has_ending)
        out << "<ending number=\"" << marks.ending_stop << "\" type=\"stop\"/>";
    if (repeat_end)
        out << "<repeat direction=\"backward\" times=\"" << marks.repeat_close << "\"/>";
    out << "</barline>\n";
}

void write_tempo(std::ostringstream& out, int tempo) {
    out << "<direction placement=\"above\"><direction-type><metronome>"
           "<beat-unit>quarter</beat-unit><per-minute>"
        << tempo << "</per-minute></metronome></direction-type><sound tempo=\"" << tempo
        << "\"/></direction>\n";
}

void write_navigation(std::ostringstream& out, skeleton::NavigationKind kind) {
    out << "<direction placement=\"above\">";
    switch (kind) {
    case skeleton::NavigationKind::kSegno:
        out << "<direction-type><segno/></direction-type><sound segno=\"segno\"/>";
        break;
    case skeleton::NavigationKind::kCoda:
        out << "<direction-type><coda/></direction-type><sound coda=\"coda\"/>";
        break;
    case skeleton::NavigationKind::kFine:
        out << "<direction-type><words>Fine</words></direction-type><sound fine=\"yes\"/>";
        break;
    case skeleton::NavigationKind::kDc:
        out << "<direction-type><words>D.C.</words></direction-type><sound dacapo=\"yes\"/>";
        break;
    case skeleton::NavigationKind::kDs:
        out << "<direction-type><words>D.S.</words></direction-type>"
               "<sound dalsegno=\"segno\"/>";
        break;
    case skeleton::NavigationKind::kToCoda:
        out << "<direction-type><words>To Coda</words></direction-type>"
               "<sound tocoda=\"coda\"/>";
        break;
    }
    out << "</direction>\n";
}

void write_note_pitch(std::ostringstream& out, const common::Pitch& pitch) {
    out << "<pitch><step>" << common::pitch_step_name(pitch.step) << "</step>";
    if (pitch.alter != 0)
        out << "<alter>" << pitch.alter << "</alter>";
    out << "<octave>" << pitch.octave << "</octave></pitch>";
}

// tie 按 (staff, voice) 追踪紧邻前拍：跨小节、跨 staff 互不串音；空小节/休止/空拍切断链。
PartTies build_measure_ties(const assemble::Track& track, std::size_t measure_count) {
    PartTies ties(measure_count);
    const std::size_t staff_count = track.staves.size();
    for (std::size_t measure_index = 0; measure_index < measure_count; ++measure_index) {
        if (measure_index >= track.measures.size() || !track.measures[measure_index].present)
            continue;
        const assemble::TrackMeasure& track_measure = track.measures[measure_index];
        const std::size_t count = std::min(staff_count, track_measure.staves.size());
        ties[measure_index].resize(count);
        for (std::size_t staff_index = 0; staff_index < count; ++staff_index) {
            const assemble::StaffMeasure& content = track_measure.staves[staff_index];
            ties[measure_index][staff_index].resize(content.beats.size());
            for (std::size_t beat_index = 0; beat_index < content.beats.size(); ++beat_index) {
                ties[measure_index][staff_index][beat_index].resize(
                    content.beats[beat_index].notes.size());
            }
        }
    }
    std::vector<std::map<int, std::vector<TiePreviousNote>>> previous(staff_count);
    for (std::size_t measure_index = 0; measure_index < measure_count; ++measure_index) {
        if (measure_index >= track.measures.size() || !track.measures[measure_index].present) {
            for (auto& staff_previous : previous) {
                staff_previous.clear();
            }
            continue;
        }
        const assemble::TrackMeasure& track_measure = track.measures[measure_index];
        const std::size_t count = std::min(staff_count, track_measure.staves.size());
        for (std::size_t staff_index = 0; staff_index < staff_count; ++staff_index) {
            if (staff_index >= count || track_measure.staves[staff_index].beats.empty()) {
                previous[staff_index].clear();
                continue;
            }
            const assemble::StaffMeasure& content = track_measure.staves[staff_index];
            for (std::size_t beat_index = 0; beat_index < content.beats.size(); ++beat_index) {
                const assemble::Beat& beat = content.beats[beat_index];
                const int voice = beat.voice;
                if (beat.kind != assemble::BeatKind::kNormal || beat.notes.empty()) {
                    previous[staff_index].erase(voice);
                    continue;
                }
                std::vector<TiePreviousNote> current;
                for (std::size_t note_index = 0; note_index < beat.notes.size(); ++note_index) {
                    const assemble::Note& note = beat.notes[note_index];
                    if (!note.written_pitch.has_value())
                        continue;
                    const int pitch = note.written_pitch->midi;
                    if (note.kind == assemble::NoteKind::kTie) {
                        auto found = previous[staff_index].find(voice);
                        if (found != previous[staff_index].end()) {
                            for (const TiePreviousNote& prior : found->second) {
                                if (prior.pitch == pitch) {
                                    ties[prior.measure][prior.staff][prior.beat][prior.note].start =
                                        true;
                                    ties[measure_index][staff_index][beat_index][note_index].stop =
                                        true;
                                    break;
                                }
                            }
                        }
                    }
                    current.push_back(
                        TiePreviousNote{measure_index, staff_index, beat_index, note_index, pitch});
                }
                previous[staff_index][voice] = std::move(current);
            }
        }
    }
    return ties;
}

void write_voice(std::ostringstream& out, const assemble::StaffMeasure& staff_measure, int voice,
                 int xml_voice, int staff, const MeasureTies& ties, const MeasureSlurs& slurs) {
    for (std::size_t beat_index = 0; beat_index < staff_measure.beats.size(); ++beat_index) {
        const assemble::Beat& beat = staff_measure.beats[beat_index];
        if (beat.voice != voice)
            continue;
        if (beat.kind == assemble::BeatKind::kRest) {
            write_rest(out, beat, xml_voice, staff);
            continue;
        }
        if (beat.kind == assemble::BeatKind::kEmpty) {
            // 未读出的拍不补音也不补休止：只推进时值并保留可选 text 标记。
            if (!beat.text.empty())
                write_beat_text(out, beat.text, staff);
            write_forward(out, duration_ticks(beat.duration, beat.dotted), xml_voice, staff);
            continue;
        }
        if (!beat.text.empty())
            write_beat_text(out, beat.text, staff);
        for (std::size_t i = 0; i < beat.notes.size(); ++i) {
            const assemble::Note& note = beat.notes[i];
            const NoteTieFlags tie =
                i < ties[beat_index].size() ? ties[beat_index][i] : NoteTieFlags{};
            out << "<note>";
            if (i > 0)
                out << "<chord/>";
            write_note_pitch(out, *note.written_pitch);
            out << "<duration>" << duration_ticks(beat.duration, beat.dotted) << "</duration>";
            if (tie.start)
                out << "<tie type=\"start\"/>";
            if (tie.stop)
                out << "<tie type=\"stop\"/>";
            out << "<voice>" << xml_voice << "</voice><type>" << duration_type(beat.duration)
                << "</type>";
            if (beat.dotted)
                out << "<dot/>";
            if (staff > 0)
                out << "<staff>" << staff << "</staff>";
            bool has_notations = false;
            if (i == 0) {
                has_notations = !slurs.starts[beat_index].empty() ||
                                !slurs.stops[beat_index].empty() || tie.start || tie.stop;
            } else {
                has_notations = tie.start || tie.stop;
            }
            if (has_notations) {
                out << "<notations>";
                if (tie.start)
                    out << "<tied type=\"start\"/>";
                if (tie.stop)
                    out << "<tied type=\"stop\"/>";
                if (i == 0) {
                    for (const int number : slurs.starts[beat_index]) {
                        out << "<slur type=\"start\" number=\"" << number << "\"/>";
                    }
                    for (const int number : slurs.stops[beat_index]) {
                        out << "<slur type=\"stop\" number=\"" << number << "\"/>";
                    }
                }
                out << "</notations>";
            }
            out << "</note>\n";
        }
    }
}

// 缺席小节的 staff 属性：用 Staff 初始值 + 该显示格前生效的变化推算，避免把调号/谱号回退成初值。
assemble::StaffMeasure effective_absent_measure(const assemble::Staff& staff,
                                                const assemble::Measure& measure,
                                                std::size_t measure_index) {
    assemble::StaffMeasure content;
    content.clef = staff.clef;
    content.key = staff.key;
    const int display =
        measure.source_index > 0 ? measure.source_index : static_cast<int>(measure_index) + 1;
    for (const skeleton::ClefChange& change : staff.clef_changes) {
        if (change.measure > 0 && change.measure <= display)
            content.clef = change.clef;
    }
    for (const assemble::KeyChange& change : staff.key_changes) {
        if (change.measure > 0 && change.measure <= display) {
            if (change.fifths.has_value()) {
                content.key = assemble::KeySignature{*change.fifths, change.major};
            } else {
                content.key.reset();
            }
        }
    }
    return content;
}

// 每 staff 的 voice 编号跨度：至少 4（1..4、5..8），beat.voice 更大时自动扩展，保证跨 staff 唯一。
int voice_stride_for(const assemble::Track& track) {
    int stride = kDefaultVoiceStride;
    for (const assemble::TrackMeasure& measure : track.measures) {
        if (!measure.present)
            continue;
        for (const assemble::StaffMeasure& staff_measure : measure.staves) {
            for (const assemble::Beat& beat : staff_measure.beats) {
                stride = std::max(stride, beat.voice + 1);
            }
        }
    }
    return stride;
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

} // namespace

Result<WriteResult> write_musicxml(const assemble::ScoreDocument& document,
                                   const std::filesystem::path& output_path,
                                   const WriteOptions& options) {
    if (document.tracks.empty())
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "MusicXML writer 需要 canonical tracks");
    auto selected = detail::resolve_write_tracks(document, options.tracks);
    if (!selected)
        return selected.error();
    if (selected.value().empty())
        return common::make_error(common::ErrorCode::kWriteFailed, "MusicXML writer 没有选中的轨");
    const StructurePlan plan = build_structure_plan(document);
    Diagnostics diagnostics = collect_diagnostics(document, selected.value(), plan);
    if (!diagnostics.errors.empty())
        return common::make_error(common::ErrorCode::kWriteFailed, join(diagnostics.errors));
    // strict：有损即拒绝，且必须在落盘前判断（不留半成品）。
    if (options.strict && !diagnostics.lossy_reasons.empty()) {
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "strict 写出被拒绝，文件有损: " +
                                      join_codes(diagnostics.lossy_reasons));
    }
    std::ostringstream out;
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<score-partwise version=\"4.0\">\n";
    if (!document.header.title.empty())
        out << "<work><work-title>" << xml_escape(document.header.title)
            << "</work-title></work>\n";
    if (!document.header.artist.empty())
        out << "<identification><creator type=\"composer\">" << xml_escape(document.header.artist)
            << "</creator></identification>\n";
    out << "<part-list>\n";
    for (std::size_t i = 0; i < selected.value().size(); ++i) {
        const assemble::Track& track = *selected.value()[i];
        out << "<score-part id=\"P" << i + 1 << "\"><part-name>"
            << xml_escape(track.header.name.empty() ? track.header.id : track.header.name)
            << "</part-name></score-part>\n";
    }
    out << "</part-list>\n";
    int written_tracks = 0;
    for (std::size_t i = 0; i < selected.value().size(); ++i) {
        const assemble::Track& track = *selected.value()[i];
        const std::size_t staff_count = track.staves.size();
        const int voice_stride = voice_stride_for(track);
        out << "<part id=\"P" << i + 1 << "\">\n";
        const PartTies ties = build_measure_ties(track, document.measures.size());
        int next_slur_number = 1;
        for (std::size_t measure_index = 0; measure_index < document.measures.size();
             ++measure_index) {
            const assemble::Measure& measure = document.measures[measure_index];
            const MeasureMarks& marks = plan.measures[measure_index];
            out << "<measure number=\"" << measure.index << "\">\n";
            const assemble::TrackMeasure& track_measure = track.measures[measure_index];
            std::vector<assemble::StaffMeasure> fallback(staff_count);
            std::vector<const assemble::StaffMeasure*> contents(staff_count, nullptr);
            if (track_measure.present) {
                for (std::size_t s = 0; s < staff_count; ++s) {
                    contents[s] = &track_measure.staves[s];
                }
            } else {
                for (std::size_t s = 0; s < staff_count; ++s) {
                    fallback[s] = effective_absent_measure(track.staves[s], measure, measure_index);
                    contents[s] = &fallback[s];
                }
            }
            write_attributes(out, track, contents, measure, measure_index == 0);
            write_left_barline(out, marks);
            if (measure_index == 0 && plan.has_tempo)
                write_tempo(out, plan.tempo);
            for (const skeleton::NavigationMark& mark : marks.nav_start) {
                write_navigation(out, mark.kind);
            }
            const int ticks = bar_ticks(measure);
            std::vector<MeasureSlurs> staff_slurs(staff_count);
            std::vector<std::vector<int>> staff_voices(staff_count);
            std::vector<bool> staff_has_beats(staff_count, false);
            for (std::size_t s = 0; s < staff_count; ++s) {
                const assemble::StaffMeasure& content = *contents[s];
                if (content.beats.empty())
                    continue;
                staff_has_beats[s] = true;
                staff_slurs[s].starts.resize(content.beats.size());
                staff_slurs[s].stops.resize(content.beats.size());
                for (const assemble::SlurSpan& span : content.slurs) {
                    if (!slur_in_range(span, content.beats.size()))
                        continue;
                    const int number = next_slur_number++;
                    staff_slurs[s].starts[static_cast<std::size_t>(span.from_beat)].push_back(
                        number);
                    staff_slurs[s].stops[static_cast<std::size_t>(span.to_beat)].push_back(number);
                }
                std::set<int> voices;
                for (const assemble::Beat& beat : content.beats) {
                    voices.insert(beat.voice);
                }
                staff_voices[s].assign(voices.begin(), voices.end());
            }
            // 时间游标顺序：staff0 的全部 voice → backup → staff1 的全部 voice → …；空 staff 用
            // 整小节休止占一个 unit。非最后一个 unit 之后 backup 回小节起点，末尾可只 forward。
            std::size_t total_units = 0;
            for (std::size_t s = 0; s < staff_count; ++s) {
                total_units += staff_has_beats[s] ? staff_voices[s].size() : 1;
            }
            std::size_t unit_index = 0;
            for (std::size_t s = 0; s < staff_count; ++s) {
                const int staff_number = staff_count > 1 ? static_cast<int>(s) + 1 : 0;
                const assemble::StaffMeasure& content = *contents[s];
                if (!staff_has_beats[s]) {
                    const int xml_voice = static_cast<int>(s) * voice_stride + 1;
                    write_whole_bar_rest(out, ticks, xml_voice, staff_number);
                    ++unit_index;
                    if (unit_index < total_units)
                        write_backup(out, ticks);
                    continue;
                }
                for (const int voice : staff_voices[s]) {
                    const int xml_voice = static_cast<int>(s) * voice_stride + voice + 1;
                    int total = 0;
                    for (const assemble::Beat& beat : content.beats) {
                        if (beat.voice == voice)
                            total += duration_ticks(beat.duration, beat.dotted);
                    }
                    write_voice(out, content, voice, xml_voice, staff_number,
                                ties[measure_index][s], staff_slurs[s]);
                    if (total < ticks)
                        write_forward(out, ticks - total, xml_voice, staff_number);
                    ++unit_index;
                    if (unit_index < total_units)
                        write_backup(out, std::max(total, ticks));
                }
            }
            for (const skeleton::NavigationMark& mark : marks.nav_end) {
                write_navigation(out, mark.kind);
            }
            write_right_barline(out, marks);
            out << "</measure>\n";
        }
        out << "</part>\n";
        ++written_tracks;
    }
    out << "</score-partwise>\n";
    const std::string text = out.str();
    const std::filesystem::path parent = output_path.parent_path();
    if (!parent.empty()) {
        std::error_code error;
        std::filesystem::create_directories(parent, error);
        if (error) {
            return common::make_error(common::ErrorCode::kWriteFailed,
                                      "无法创建输出目录: " + parent.string());
        }
    }
    std::ofstream file(output_path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "无法写 MusicXML: " + output_path.string());
    }
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    file.close();
    if (!file) {
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "写 MusicXML 失败: " + output_path.string());
    }
    WriteResult result;
    result.output_path = output_path.string();
    result.bytes = text.size();
    result.measures = static_cast<int>(document.measures.size());
    result.tracks = written_tracks;
    result.incomplete_beats = diagnostics.incomplete_beats;
    result.warnings = std::move(diagnostics.warnings);
    result.lossy = !diagnostics.lossy_reasons.empty();
    result.lossy_reasons = std::move(diagnostics.lossy_reasons);
    return result;
}

} // namespace aiaomr::writers
