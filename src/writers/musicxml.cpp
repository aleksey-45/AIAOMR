#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "aiaomr/writers/api.hpp"
#include "musicxml_plan.hpp"
#include "track_select.hpp"

// MusicXML 4.0 写出：tie/slur 布局 + 元素序列化 + 时间游标（voice/backup/forward）。
// 结构规划（repeat/ending/barline/navigation/tempo）与模型诊断在 musicxml_plan.cpp；
// 写前诊断/严格判定在 write_musicxml 入口完成，有损时 strict 不落盘。

namespace aiaomr::writers {
namespace {

using detail::bar_ticks;
using detail::build_structure_plan;
using detail::collect_diagnostics;
using detail::Diagnostics;
using detail::duration_ticks;
using detail::join;
using detail::join_codes;
using detail::kDivisions;
using detail::measure_source_key;
using detail::MeasureMarks;
using detail::slur_in_range;
using detail::StructurePlan;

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
    const bool multi = staff_count > 1;
    out << "<attributes><divisions>" << kDivisions << "</divisions>";
    for (std::size_t s = 0; s < staff_count; ++s) {
        if (staff_measures[s]->key.has_value())
            write_key(out, *staff_measures[s]->key, multi ? static_cast<int>(s) + 1 : 0);
    }
    out << "<time><beats>" << measure.time_beats << "</beats><beat-type>" << measure.time_beat_type
        << "</beat-type></time>";
    if (first_measure && multi)
        out << "<staves>" << staff_count << "</staves>";
    for (std::size_t s = 0; s < staff_count; ++s)
        write_clef(out, staff_measures[s]->clef, multi ? static_cast<int>(s) + 1 : 0);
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
    std::vector<std::map<int, std::vector<TiePreviousNote>>> previous(staff_count);
    for (std::size_t measure_index = 0; measure_index < measure_count; ++measure_index) {
        const assemble::TrackMeasure& track_measure = track.measures[measure_index];
        if (!track_measure.present) {
            for (auto& staff_previous : previous) {
                staff_previous.clear();
            }
            continue;
        }
        ties[measure_index].resize(staff_count);
        for (std::size_t staff_index = 0; staff_index < staff_count; ++staff_index) {
            const assemble::StaffMeasure& content = track_measure.staves[staff_index];
            if (content.beats.empty()) {
                previous[staff_index].clear();
                continue;
            }
            MeasureTies& measure_ties = ties[measure_index][staff_index];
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
                    const int pitch = note.written_pitch->midi;
                    if (note.kind == assemble::NoteKind::kTie) {
                        const auto found = previous[staff_index].find(voice);
                        if (found != previous[staff_index].end()) {
                            for (const TiePreviousNote& prior : found->second) {
                                if (prior.pitch == pitch) {
                                    ties[prior.measure][prior.staff][prior.beat][prior.note].start =
                                        true;
                                    beat_ties[note_index].stop = true;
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

int write_voice(std::ostringstream& out, const assemble::StaffMeasure& staff_measure, int voice,
                int xml_voice, int staff, const MeasureTies& ties, const MeasureSlurs& slurs,
                const detail::MeasureSlides& slides) {
    int total = 0;
    for (std::size_t beat_index = 0; beat_index < staff_measure.beats.size(); ++beat_index) {
        const assemble::Beat& beat = staff_measure.beats[beat_index];
        if (beat.voice != voice)
            continue;
        const int ticks = duration_ticks(beat.duration, beat.dotted);
        total += ticks;
        if (beat.kind == assemble::BeatKind::kRest) {
            write_rest(out, beat, xml_voice, staff);
            continue;
        }
        if (beat.kind == assemble::BeatKind::kEmpty) {
            // 未读出的拍不补音也不补休止：只推进时值并保留可选 text 标记。
            if (!beat.text.empty())
                write_beat_text(out, beat.text, staff);
            write_forward(out, ticks, xml_voice, staff);
            continue;
        }
        if (!beat.text.empty())
            write_beat_text(out, beat.text, staff);
        for (std::size_t i = 0; i < beat.notes.size(); ++i) {
            const assemble::Note& note = beat.notes[i];
            const NoteTieFlags tie = ties[beat_index][i];
            const detail::NoteSlideFlags& slide = slides[beat_index][i];
            out << "<note>";
            if (i > 0)
                out << "<chord/>";
            write_note_pitch(out, *note.written_pitch);
            out << "<duration>" << ticks << "</duration>";
            if (tie.start)
                out << "<tie type=\"start\"/>";
            if (tie.stop)
                out << "<tie type=\"stop\"/>";
            out << "<voice>" << xml_voice << "</voice><type>" << duration_type(beat.duration)
                << "</type>";
            if (beat.dotted)
                out << "<dot/>";
            // 闷音 X / 括号（幽灵）音：notehead 承载；XSD 顺序在 dot 之后、staff 之前。
            if (note.kind == assemble::NoteKind::kDead || note.ghost) {
                out << "<notehead";
                if (note.ghost)
                    out << " parentheses=\"yes\"";
                out << ">" << (note.kind == assemble::NoteKind::kDead ? "x" : "normal")
                    << "</notehead>";
            }
            if (staff > 0)
                out << "<staff>" << staff << "</staff>";
            const bool has_slide = !slide.starts.empty() || !slide.stops.empty();
            bool has_notations = tie.start || tie.stop || has_slide;
            if (i == 0) {
                has_notations = has_notations || !slurs.starts[beat_index].empty() ||
                                !slurs.stops[beat_index].empty();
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
                for (const int number : slide.starts) {
                    out << "<slide type=\"start\" line-type=\"solid\" number=\"" << number
                        << "\"/>";
                }
                for (const int number : slide.stops) {
                    out << "<slide type=\"stop\" number=\"" << number << "\"/>";
                }
                out << "</notations>";
            }
            out << "</note>\n";
        }
    }
    return total;
}

// 缺席小节的 staff 属性：用 Staff 初始值 + 该显示格前生效的变化推算，避免把调号/谱号回退成初值。
assemble::StaffMeasure effective_absent_measure(const assemble::Staff& staff,
                                                const assemble::Measure& measure) {
    assemble::StaffMeasure content;
    content.clef = staff.clef;
    content.key = staff.key;
    const int display = measure_source_key(measure);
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
    const std::vector<const assemble::Track*>& tracks = selected.value();
    const StructurePlan plan = build_structure_plan(document);
    Diagnostics diagnostics = collect_diagnostics(document, tracks, plan);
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
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        const assemble::Track& track = *tracks[i];
        out << "<score-part id=\"P" << i + 1 << "\"><part-name>"
            << xml_escape(track.header.name.empty() ? track.header.id : track.header.name)
            << "</part-name></score-part>\n";
    }
    out << "</part-list>\n";
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        const assemble::Track& track = *tracks[i];
        const std::size_t staff_count = track.staves.size();
        const int voice_stride = voice_stride_for(track);
        out << "<part id=\"P" << i + 1 << "\">\n";
        const PartTies ties = build_measure_ties(track, document.measures.size());
        const detail::SlideLayout slide_layout =
            detail::build_part_slides(track, document.measures.size());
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
                    fallback[s] = effective_absent_measure(track.staves[s], measure);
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
            std::vector<uint8_t> staff_has_beats(staff_count, 0);
            for (std::size_t s = 0; s < staff_count; ++s) {
                const assemble::StaffMeasure& content = *contents[s];
                if (content.beats.empty())
                    continue;
                staff_has_beats[s] = 1;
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
                    const int total = write_voice(out, content, voice, xml_voice, staff_number,
                                                  ties[measure_index][s], staff_slurs[s],
                                                  slide_layout.slides[measure_index][s]);
                    if (total < ticks)
                        write_forward(out, ticks - total, xml_voice, staff_number);
                    ++unit_index;
                    // 不足拍号时上面已 forward 补齐，故回退量 = 本 unit 实际推进量 max(total,
                    // ticks)。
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
    // 原子落盘：先写 <out>.tmp 再改名（与 gp7/write.cpp 同口径）；写失败时既有目标文件保持原样。
    std::filesystem::path temporary = output_path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            return common::make_error(common::ErrorCode::kWriteFailed,
                                      "无法写 MusicXML 临时文件: " + temporary.string());
        }
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        file.flush();
        file.close();
        if (!file) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            return common::make_error(common::ErrorCode::kWriteFailed,
                                      "写 MusicXML 失败: " + output_path.string());
        }
    }
    std::error_code rename_error;
    std::filesystem::rename(temporary, output_path, rename_error);
    if (rename_error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "原子改名失败: " + output_path.string());
    }
    WriteResult result;
    result.output_path = output_path.string();
    result.bytes = text.size();
    result.measures = static_cast<int>(document.measures.size());
    result.tracks = static_cast<int>(tracks.size());
    result.incomplete_beats = diagnostics.incomplete_beats;
    result.warnings = std::move(diagnostics.warnings);
    result.lossy = !diagnostics.lossy_reasons.empty();
    result.lossy_reasons = std::move(diagnostics.lossy_reasons);
    return result;
}

} // namespace aiaomr::writers
