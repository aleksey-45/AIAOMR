#include "gpif.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/pitch.hpp"

// GPIF XML 与 Content/PartConfiguration 生成（投影值对象 -> 文本/字节）；设计口径见 gpif.cpp。

namespace aiaomr::writers::detail {
namespace {

// ---- XML / GPIF 片段 ----

// 自由文本全部走 CDATA；内容里的 "]]>" 拆成多段 CDATA，保证 XML 合法。
std::string cdata(std::string_view text) {
    std::string out = "<![CDATA[";
    std::size_t start = 0;
    while (true) {
        const std::size_t end = text.find("]]>", start);
        if (end == std::string_view::npos) {
            out.append(text.substr(start));
            break;
        }
        out.append(text.substr(start, end - start));
        out += "]]]]><![CDATA[>";
        start = end + 3;
    }
    out += "]]>";
    return out;
}

void append_cdata_element(std::string& out, std::string_view name, std::string_view text) {
    out += '<';
    out += name;
    out += '>';
    out += cdata(text);
    out += "</";
    out += name;
    out += ">\n";
}

std::string pitch_xml(const common::Pitch& pitch) {
    std::string accidental;
    if (pitch.alter > 0) {
        accidental.assign(static_cast<std::size_t>(pitch.alter), '#');
    } else if (pitch.alter < 0) {
        accidental.assign(static_cast<std::size_t>(-pitch.alter), 'b');
    }
    std::string xml = "<Pitch><Step>";
    xml += common::pitch_step_name(pitch.step);
    xml += "</Step><Accidental>";
    xml += accidental;
    xml += "</Accidental><Octave>";
    xml += std::to_string(pitch.octave + 1); // GPIF/alphaTab 口径：C5 = 60（科学音高 +1）
    xml += "</Octave></Pitch>";
    return xml;
}

const char* clef_name(skeleton::Clef clef) {
    return clef == skeleton::Clef::kBass ? "F4" : "G2";
}

const char* note_value_name(assemble::DurationValue value) {
    switch (value) {
    case assemble::DurationValue::kWhole:
        return "Whole";
    case assemble::DurationValue::kHalf:
        return "Half";
    case assemble::DurationValue::kQuarter:
        return "Quarter";
    case assemble::DurationValue::kEighth:
        return "Eighth";
    case assemble::DurationValue::kSixteenth:
        return "16th";
    case assemble::DurationValue::kThirtySecond:
        return "32nd";
    case assemble::DurationValue::kSixtyFourth:
        return "64th";
    }
    return "Quarter";
}

// GPIF Track/Transpose：pitch = octave*12 + chromatic（chromatic 0..11，octave 向下取整）。
int floor_div(int value, int divisor) {
    int quotient = value / divisor;
    if ((value % divisor != 0) && ((value < 0) != (divisor < 0))) {
        --quotient;
    }
    return quotient;
}

std::string join_ids(const std::vector<int>& ids) {
    std::string text;
    for (std::size_t index = 0; index < ids.size(); ++index) {
        if (index > 0) {
            text += ' ';
        }
        text += std::to_string(ids[index]);
    }
    return text;
}

int measure_display_number(const assemble::Measure& measure, std::size_t position) {
    return measure.source_index > 0 ? measure.source_index : static_cast<int>(position) + 1;
}

// GPIF 的 SystemsLayout 是空格分隔的“每 system 小节数”列表（alphaTab GpifParser 按空格
// 拆分；真实 GPIF 如 aitsura_zenin_dousoukai 的源文件即 `[4 4 ...]`）。系统边界是显示小节号，
// 多小节休止展开后落在该显示格最后一个物理小节之后；无显式边界沿用旧的固定 4。
std::string systems_layout_text(const assemble::ScoreDocument& document) {
    if (document.system_break_after.empty()) {
        return "4";
    }
    std::vector<int> counts;
    std::size_t segment_start = 0;
    std::size_t break_index = 0;
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const int display = measure_display_number(document.measures[index], index);
        const bool last_of_display =
            index + 1 == document.measures.size() ||
            measure_display_number(document.measures[index + 1], index + 1) != display;
        if (last_of_display && break_index < document.system_break_after.size() &&
            display == document.system_break_after[break_index]) {
            counts.push_back(static_cast<int>(index + 1 - segment_start));
            segment_start = index + 1;
            ++break_index;
        }
    }
    counts.push_back(static_cast<int>(document.measures.size() - segment_start));
    return join_ids(counts);
}

// 与乐器无关的静态 InstrumentSet（原型验证：acousticPiano 类型对 pitched-only /
// String+Fret 均被 alphaTab/MuseScore 接受；回放 program 由 Sounds/MIDI 决定）。
constexpr const char* kInstrumentSet =
    "<InstrumentSet><Name>Acoustic Piano</Name><Type>acousticPiano</Type><LineCount>5</LineCount>"
    "<Elements><Element><Name>Pitched</Name><Type>pitched</Type><SoundbankName></SoundbankName>"
    "<Articulations><Articulation><Name></Name><StaffLine>0</StaffLine>"
    "<Noteheads>noteheadBlack noteheadHalf noteheadWhole</Noteheads>"
    "<TechniquePlacement>outside</TechniquePlacement><TechniqueSymbol></TechniqueSymbol>"
    "<InputMidiNumbers></InputMidiNumbers><OutputRSESound></OutputRSESound>"
    "<OutputMidiNumber>0</OutputMidiNumber></Articulation></Articulations></Element></Elements>"
    "</InstrumentSet>";

} // namespace

std::string build_part_configuration(const std::vector<ProjectTrack>& tracks) {
    auto append_be32 = [](std::string& out, std::uint32_t value) {
        out += static_cast<char>((value >> 24) & 0xFFu);
        out += static_cast<char>((value >> 16) & 0xFFu);
        out += static_cast<char>((value >> 8) & 0xFFu);
        out += static_cast<char>(value & 0xFFu);
    };
    std::string bytes;
    append_be32(bytes, static_cast<std::uint32_t>(tracks.size() + 1));
    bytes += '\0'; // view 0: isMultiRest=false
    append_be32(bytes, static_cast<std::uint32_t>(tracks.size()));
    for (const ProjectTrack& track : tracks) {
        bytes += static_cast<char>(track.tablature ? 0x03 : 0x01);
    }
    for (const ProjectTrack& track : tracks) {
        bytes += '\0';
        append_be32(bytes, 1);
        bytes += static_cast<char>(track.tablature ? 0x03 : 0x01);
    }
    append_be32(bytes, 1); // alphaTab 写出的尾部字段（读取端不消费，保持同构）
    return bytes;
}

std::string build_gpif(const assemble::ScoreDocument& document, const Gp7Projection& projection) {
    struct RhythmOut {
        assemble::DurationValue duration{assemble::DurationValue::kQuarter};
        bool dotted{false};
    };
    struct BarOut {
        int id{0};
        skeleton::Clef clef{skeleton::Clef::kTreble};
        std::array<int, 4> voice_ids{-1, -1, -1, -1};
    };
    struct VoiceOut {
        int id{0};
        std::vector<int> beat_ids;
    };
    struct BeatOut {
        int id{0};
        int rhythm_id{0};
        bool legato_origin{false};
        bool legato_destination{false};
        std::string text;
        std::vector<int> note_ids;
    };
    struct NoteOut {
        int id{0};
        ProjectNote note;
    };

    const std::vector<ProjectTrack>& tracks = projection.tracks;
    std::vector<RhythmOut> rhythms;
    const auto rhythm_id = [&rhythms](assemble::DurationValue duration, bool dotted) -> int {
        for (std::size_t index = 0; index < rhythms.size(); ++index) {
            if (rhythms[index].duration == duration && rhythms[index].dotted == dotted) {
                return static_cast<int>(index);
            }
        }
        rhythms.push_back(RhythmOut{duration, dotted});
        return static_cast<int>(rhythms.size()) - 1;
    };

    // 先分配全部 id：Bar 按 (track, measure, staff) 顺序；Voice/Beat/Note 全局顺序。
    std::vector<BarOut> bars;
    std::vector<VoiceOut> voices;
    std::vector<BeatOut> beats;
    std::vector<NoteOut> notes;
    std::vector<std::vector<std::vector<int>>> bar_ids(tracks.size());
    for (std::size_t track_index = 0; track_index < tracks.size(); ++track_index) {
        const ProjectTrack& track = tracks[track_index];
        bar_ids[track_index].resize(track.bars.size());
        for (std::size_t measure_index = 0; measure_index < track.bars.size(); ++measure_index) {
            bar_ids[track_index][measure_index].resize(track.bars[measure_index].size());
            for (std::size_t staff_index = 0; staff_index < track.bars[measure_index].size();
                 ++staff_index) {
                const ProjectBar& bar = track.bars[measure_index][staff_index];
                BarOut bar_out;
                bar_out.id = static_cast<int>(bars.size());
                bar_out.clef = bar.clef;
                for (int voice = 0; voice < 4; ++voice) {
                    if (bar.voices[static_cast<std::size_t>(voice)].empty()) {
                        continue;
                    }
                    VoiceOut voice_out;
                    voice_out.id = static_cast<int>(voices.size());
                    for (const ProjectBeat& beat : bar.voices[static_cast<std::size_t>(voice)]) {
                        BeatOut beat_out;
                        beat_out.id = static_cast<int>(beats.size());
                        beat_out.rhythm_id = rhythm_id(beat.duration, beat.dotted);
                        beat_out.legato_origin = beat.legato_origin;
                        beat_out.legato_destination = beat.legato_destination;
                        beat_out.text = beat.text;
                        for (const ProjectNote& note : beat.notes) {
                            NoteOut note_out;
                            note_out.id = static_cast<int>(notes.size());
                            note_out.note = note;
                            notes.push_back(note_out);
                            beat_out.note_ids.push_back(note_out.id);
                        }
                        beats.push_back(std::move(beat_out));
                        voice_out.beat_ids.push_back(beats.back().id);
                    }
                    voices.push_back(std::move(voice_out));
                    bar_out.voice_ids[static_cast<std::size_t>(voice)] = voices.back().id;
                }
                bars.push_back(bar_out);
                bar_ids[track_index][measure_index][staff_index] = bar_out.id;
            }
        }
    }

    const assemble::ScoreHeader& header = document.header;
    const std::string systems_layout = systems_layout_text(document);
    std::string xml;
    xml.reserve(64 * 1024 + notes.size() * 420);
    xml += "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<GPIF>\n";
    xml += "<GPVersion>7</GPVersion>\n";
    xml += "<GPRevision required=\"12021\" recommended=\"12023\">12025</GPRevision>\n";
    xml += "<Encoding><EncodingDescription>GP7</EncodingDescription></Encoding>\n";
    xml += "<Score>\n";
    append_cdata_element(xml, "Title", header.title);
    append_cdata_element(xml, "SubTitle", "");
    append_cdata_element(xml, "Artist", header.artist);
    append_cdata_element(xml, "Album", "");
    append_cdata_element(xml, "Words", "");
    append_cdata_element(xml, "Music", "");
    append_cdata_element(xml, "WordsAndMusic", "");
    append_cdata_element(xml, "Copyright", "");
    append_cdata_element(xml, "Tabber", header.tabber);
    append_cdata_element(xml, "Instructions", "");
    append_cdata_element(xml, "Notices", "");
    append_cdata_element(xml, "FirstPageHeader", "");
    append_cdata_element(xml, "FirstPageFooter", "");
    append_cdata_element(xml, "PageHeader", "");
    append_cdata_element(xml, "PageFooter", "");
    xml += "<ScoreSystemsDefaultLayout>4</ScoreSystemsDefaultLayout>\n";
    xml += "<ScoreSystemsLayout>" + systems_layout + "</ScoreSystemsLayout>\n";
    xml += "<ScoreZoomPolicy>Value</ScoreZoomPolicy>\n<ScoreZoom>1</ScoreZoom>\n";
    xml += "<MultiVoice>1</MultiVoice>\n</Score>\n";

    xml += "<MasterTrack>\n<Tracks>";
    for (std::size_t track_index = 0; track_index < tracks.size(); ++track_index) {
        if (track_index > 0) {
            xml += ' ';
        }
        xml += std::to_string(track_index);
    }
    xml += "</Tracks>\n<Automations>\n<Automation>\n<Type>Tempo</Type>\n<Linear>false</Linear>\n";
    xml += "<Bar>0</Bar>\n<Position>0</Position>\n<Visible>true</Visible>\n<Value>";
    xml += std::to_string(header.tempo);
    xml += " 2</Value>\n</Automation>\n</Automations>\n</MasterTrack>\n<AudioTracks/>\n<Tracks>\n";

    for (std::size_t track_index = 0; track_index < tracks.size(); ++track_index) {
        const ProjectTrack& track = tracks[track_index];
        const int transpose_octave = floor_div(track.transpose, 12);
        const int transpose_chromatic = track.transpose - transpose_octave * 12;
        xml += "<Track id=\"" + std::to_string(track_index) + "\">\n";
        xml += "<Name>" + cdata(track.name) + "</Name>\n";
        xml += "<ShortName><![CDATA[]]></ShortName>\n<Color>255 0 0</Color>\n";
        xml += "<SystemsDefautLayout>4</SystemsDefautLayout>\n";
        xml += "<SystemsLayout>" + systems_layout + "</SystemsLayout>\n";
        xml += "<PalmMute>0</PalmMute>\n<PlayingStyle>Default</PlayingStyle>\n";
        xml += "<IconId>10</IconId>\n";
        xml += kInstrumentSet;
        xml += "\n<Transpose>\n<Chromatic>" + std::to_string(transpose_chromatic) +
               "</Chromatic>\n<Octave>" + std::to_string(transpose_octave) +
               "</Octave>\n</Transpose>\n<ForcedSound>-1</ForcedSound>\n";
        xml += "<Sounds>\n<Sound>\n<Name>" + cdata(track.name) + "</Name>\n<Label>" +
               cdata(track.name) + "</Label>\n<Path>Midi/" + std::to_string(track.program) +
               "</Path>\n<Role>User</Role>\n<MIDI>\n<LSB>0</LSB>\n<MSB>0</MSB>\n<Program>" +
               std::to_string(track.program) + "</Program>\n</MIDI>\n</Sound>\n</Sounds>\n";
        // GP7 无 7 轨通道上限：primary/secondary 按 2 个一组分配，超过 8 轨回绕。
        const int primary_channel = static_cast<int>((track_index % 8) * 2);
        const int secondary_channel = primary_channel + 1;
        xml += "<MidiConnection>\n<Port>0</Port>\n<PrimaryChannel>" +
               std::to_string(primary_channel) + "</PrimaryChannel>\n<SecondaryChannel>" +
               std::to_string(secondary_channel) +
               "</SecondaryChannel>\n<ForeOneChannelPerString>false</ForeOneChannelPerString>\n"
               "</MidiConnection>\n<PlaybackState>Default</PlaybackState>\n"
               "<AudioEngineState>RSE</AudioEngineState>\n<Lyrics dispatched=\"true\"/>\n"
               "<Staves>\n";
        std::string pitches;
        for (std::size_t index = 0; index < track.tuning.size(); ++index) {
            if (index > 0) {
                pitches += ' ';
            }
            pitches += std::to_string(track.tuning[index]);
        }
        const char* tuning_instrument =
            track.tablature && track.instrument == common::Instrument::kBass ? "Bass" : "Guitar";
        for (int staff_index = 0; staff_index < track.staff_count; ++staff_index) {
            xml += "<Staff>\n<Properties>\n";
            xml += "<Property name=\"CapoFret\"><Fret>0</Fret></Property>\n";
            xml += "<Property name=\"FretCount\"><Number>" + std::to_string(track.fret_count) +
                   "</Number></Property>\n";
            xml += "<Property name=\"Tuning\"><Pitches>" + pitches + "</Pitches><Instrument>" +
                   tuning_instrument +
                   "</Instrument><Label><![CDATA[]]></Label><LabelVisible>true</LabelVisible>"
                   "</Property>\n<Name><![CDATA[Standard]]></Name>\n</Properties>\n</Staff>\n";
        }
        xml += "</Staves>\n</Track>\n";
    }
    xml += "</Tracks>\n";

    xml += "<MasterBars>\n";
    for (std::size_t measure_index = 0; measure_index < document.measures.size(); ++measure_index) {
        const assemble::Measure& measure = document.measures[measure_index];
        const WrittenKey& key = projection.keys[measure_index];
        xml += "<MasterBar>\n<Key>\n<AccidentalCount>" + std::to_string(key.fifths) +
               "</AccidentalCount>\n<Mode>";
        xml += key.major ? "Major" : "Minor";
        xml += "</Mode>\n<TransposeAs>";
        xml += key.fifths < 0 ? "Flats" : "Sharps";
        xml += "</TransposeAs>\n</Key>\n<Time>" + std::to_string(measure.time_beats) + "/" +
               std::to_string(measure.time_beat_type) + "</Time>\n<Bars>";
        bool first = true;
        for (std::size_t track_index = 0; track_index < tracks.size(); ++track_index) {
            for (const int bar_id : bar_ids[track_index][measure_index]) {
                if (!first) {
                    xml += ' ';
                }
                first = false;
                xml += std::to_string(bar_id);
            }
        }
        xml += "</Bars>\n</MasterBar>\n";
    }
    xml += "</MasterBars>\n";

    xml += "<Bars>\n";
    for (const BarOut& bar : bars) {
        const std::vector<int> voice_ids(bar.voice_ids.begin(), bar.voice_ids.end());
        xml += "<Bar id=\"" + std::to_string(bar.id) + "\">\n<Clef>" + clef_name(bar.clef) +
               "</Clef>\n<Voices>" + join_ids(voice_ids) + "</Voices>\n</Bar>\n";
    }
    xml += "</Bars>\n";

    xml += "<Voices>\n";
    for (const VoiceOut& voice : voices) {
        xml += "<Voice id=\"" + std::to_string(voice.id) + "\">\n<Beats>" +
               join_ids(voice.beat_ids) + "</Beats>\n</Voice>\n";
    }
    xml += "</Voices>\n";

    xml += "<Beats>\n";
    for (const BeatOut& beat : beats) {
        xml += "<Beat id=\"" + std::to_string(beat.id) + "\">\n<Dynamic>MF</Dynamic>\n";
        // GPIF 乐句 slur = Beat 级 <Legato origin destination> 链（起点 T/F、中间 T/T、终点
        // F/T），放在 Rhythm 之前（同真实 GPIF / alphaTab GpifWriter）；不写 Note 级 Hopo*。
        if (beat.legato_origin || beat.legato_destination) {
            xml += "<Legato origin=\"";
            xml += beat.legato_origin ? "true" : "false";
            xml += "\" destination=\"";
            xml += beat.legato_destination ? "true" : "false";
            xml += "\" />\n";
        }
        xml += "<Rhythm ref=\"" + std::to_string(beat.rhythm_id) +
               "\"/>\n<ConcertPitchStemOrientation>Undefined</ConcertPitchStemOrientation>\n";
        if (!beat.text.empty()) {
            xml += "<FreeText>" + cdata(beat.text) + "</FreeText>\n";
        }
        if (!beat.note_ids.empty()) {
            xml += "<Notes>" + join_ids(beat.note_ids) + "</Notes>\n";
        }
        xml += "</Beat>\n";
    }
    xml += "</Beats>\n";

    xml += "<Notes>\n";
    for (const NoteOut& note_out : notes) {
        const ProjectNote& note = note_out.note;
        xml += "<Note id=\"" + std::to_string(note_out.id) + "\">\n";
        if (note.tie_origin || note.tie_destination) {
            xml += "<Tie origin=\"";
            xml += note.tie_origin ? "true" : "false";
            xml += "\" destination=\"";
            xml += note.tie_destination ? "true" : "false";
            xml += "\" />\n";
        }
        xml += "<InstrumentArticulation>0</InstrumentArticulation>\n<Properties>\n";
        xml += "<Property name=\"ConcertPitch\">" + pitch_xml(note.concert) + "</Property>\n";
        xml += "<Property name=\"TransposedPitch\">" + pitch_xml(note.transposed) + "</Property>\n";
        if (note.string >= 0) {
            xml += "<Property name=\"String\"><String>" + std::to_string(note.string) +
                   "</String></Property>\n<Property name=\"Fret\"><Fret>" +
                   std::to_string(note.fret) + "</Fret></Property>\n";
        } else {
            // pitched-only：alphaTab 用 octave*12+tone 得实音；不写 String/Fret。
            xml += "<Property name=\"Octave\"><Number>" + std::to_string(note.sounding / 12) +
                   "</Number></Property>\n<Property name=\"Tone\"><Step>" +
                   std::to_string(note.sounding % 12) + "</Step></Property>\n";
        }
        xml += "<Property name=\"Midi\"><Number>" + std::to_string(note.sounding) +
               "</Number></Property>\n</Properties>\n</Note>\n";
    }
    xml += "</Notes>\n";

    xml += "<Rhythms>\n";
    for (std::size_t index = 0; index < rhythms.size(); ++index) {
        xml += "<Rhythm id=\"" + std::to_string(index) + "\">\n<NoteValue>" +
               note_value_name(rhythms[index].duration) + "</NoteValue>\n";
        if (rhythms[index].dotted) {
            xml += "<AugmentationDot count=\"1\" />\n";
        }
        xml += "</Rhythm>\n";
    }
    xml += "</Rhythms>\n</GPIF>\n";
    return xml;
}

} // namespace aiaomr::writers::detail
