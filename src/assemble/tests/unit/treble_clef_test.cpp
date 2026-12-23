// T20：treble 谱号在 assemble 的读取/序列化：staff_pitch 高音谱号音高映射、
// canonical treble staff 校验、score_doc JSON treble 往返（bass 路径保持）。
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/common/pitch.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../layout/staff_pitch.hpp"

namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace common = aiaomr::common;
namespace assemble = aiaomr::assemble;
namespace detail = aiaomr::assemble::detail;

namespace {

measure::NoteHead make_head(measure::NoteHeadPosition position, int line_index, int space_index) {
    measure::NoteHead head;
    head.position = position;
    head.line_index = line_index;
    head.space_index = space_index;
    return head;
}

detail::PitchContext make_context(skeleton::Clef clef, int fifths = 0, int clef_transpose = 0) {
    detail::PitchContext context;
    context.clef = clef;
    context.key_fifths = fifths;
    context.tuning = {28, 33, 38, 43};
    context.fret_count = 24;
    context.clef_transpose = clef_transpose;
    return context;
}

int pitch_of(measure::NoteHeadPosition position, int line_index, int space_index,
             const detail::PitchContext& context) {
    measure::StaffSymbols symbols;
    symbols.noteheads.push_back(make_head(position, line_index, space_index));
    const auto pitch = detail::staff_head_pitch(0, symbols, context);
    REQUIRE(pitch.has_value());
    return pitch.value_or(-1);
}

assemble::Beat note_beat(std::vector<assemble::Note> notes) {
    assemble::Beat beat;
    beat.duration = assemble::DurationValue::kQuarter;
    beat.notes = std::move(notes);
    return beat;
}

assemble::Beat rest_beat() {
    assemble::Beat beat;
    beat.duration = assemble::DurationValue::kQuarter;
    beat.kind = assemble::BeatKind::kRest;
    return beat;
}

assemble::Note written_note(int written_midi, int key_fifths) {
    assemble::Note note;
    note.kind = assemble::NoteKind::kNormal;
    note.staff = 0;
    note.written_pitch = common::pitch_from_midi(written_midi, key_fifths);
    return note;
}

assemble::Note tab_note(int string, int fret, int written_midi) {
    assemble::Note note = written_note(written_midi, 0);
    note.string = string;
    note.fret = fret;
    note.tab = common::TabPosition{string, fret};
    return note;
}

// 1 小节、2 轨：vocal（非目标、treble staff-only）+ bass（目标、bass+TAB）。
assemble::ScoreDocument treble_document() {
    assemble::ScoreDocument document;
    document.header.title = "Treble Test";
    document.header.tempo = 100;
    assemble::Measure measure;
    measure.index = 1;
    measure.source_index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    document.measures.push_back(measure);

    assemble::Track vocal;
    vocal.header.id = "vocal";
    vocal.header.name = "Vocal";
    vocal.header.instrument = common::Instrument::kVocal;
    vocal.header.transpose_semitones = 0;
    vocal.header.string_count = 0;
    vocal.header.fret_count = 24;
    vocal.header.clef_transpose = 0;
    assemble::Staff vocal_staff;
    vocal_staff.index = 0;
    vocal_staff.clef = skeleton::Clef::kTreble;
    vocal_staff.key = assemble::KeySignature{0, true};
    vocal.staves.push_back(vocal_staff);
    {
        assemble::TrackMeasure track_measure;
        track_measure.measure_index = 1;
        track_measure.present = true;
        assemble::StaffMeasure content;
        content.clef = skeleton::Clef::kTreble;
        content.key = assemble::KeySignature{0, true};
        content.beats = {note_beat({written_note(71, 0)}), rest_beat(), rest_beat(), rest_beat()};
        track_measure.staves.push_back(std::move(content));
        vocal.measures.push_back(std::move(track_measure));
    }
    document.tracks.push_back(std::move(vocal));

    assemble::Track bass;
    bass.header.id = "bass";
    bass.header.name = "Bass";
    bass.header.instrument = common::Instrument::kBass;
    bass.header.transpose_semitones = -12;
    bass.header.string_count = 4;
    bass.header.tuning = {28, 33, 38, 43};
    bass.header.fret_count = 24;
    bass.header.clef_transpose = -12;
    bass.header.program = 33;
    assemble::Staff bass_staff;
    bass_staff.index = 0;
    bass_staff.clef = skeleton::Clef::kBass;
    bass_staff.key = assemble::KeySignature{0, true};
    bass.staves.push_back(bass_staff);
    {
        assemble::TrackMeasure track_measure;
        track_measure.measure_index = 1;
        track_measure.present = true;
        assemble::StaffMeasure content;
        content.clef = skeleton::Clef::kBass;
        content.key = assemble::KeySignature{0, true};
        content.beats = {note_beat({tab_note(1, 0, 40)}), rest_beat(), rest_beat(), rest_beat()};
        track_measure.staves.push_back(std::move(content));
        bass.measures.push_back(std::move(track_measure));
    }
    document.tracks.push_back(std::move(bass));
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

} // namespace

TEST_CASE("T20 staff pitch: treble 谱号线/间/加线 → 写谱音高（bass 路径不变）",
          "[assemble][staff_pitch][clef]") {
    using measure::NoteHeadPosition::kInSpace;
    using measure::NoteHeadPosition::kOnLine;
    // 高音谱表：下线 E4、中线 B4、上线 F5；谱号移调 0 = 写谱音高。
    CHECK(pitch_of(kOnLine, 4, -1, make_context(skeleton::Clef::kTreble)) == 64);
    CHECK(pitch_of(kOnLine, 2, -1, make_context(skeleton::Clef::kTreble)) == 71);
    CHECK(pitch_of(kOnLine, 0, -1, make_context(skeleton::Clef::kTreble)) == 77);
    // 最上间 E5；上下第一条加线 C4 / A5。
    CHECK(pitch_of(kInSpace, -1, 0, make_context(skeleton::Clef::kTreble)) == 76);
    CHECK(pitch_of(kOnLine, 5, -1, make_context(skeleton::Clef::kTreble)) == 60);
    CHECK(pitch_of(kOnLine, -1, -1, make_context(skeleton::Clef::kTreble)) == 81);
    // 调号 2 升号：F5 → F#5；E4 不受影响。
    CHECK(pitch_of(kOnLine, 0, -1, make_context(skeleton::Clef::kTreble, 2)) == 78);
    CHECK(pitch_of(kOnLine, 4, -1, make_context(skeleton::Clef::kTreble, 2)) == 64);
    // guitar/bass 的谱号八度参数 −12：写谱 F5 → 发声 F4。
    CHECK(pitch_of(kOnLine, 0, -1, make_context(skeleton::Clef::kTreble, 0, -12)) == 65);
    // 贝斯路径保持：下线 G2 → 发声 G1（−12）。
    CHECK(pitch_of(kOnLine, 4, -1, make_context(skeleton::Clef::kBass, 0, -12)) == 31);
    // 未知谱号仍不猜。
    measure::StaffSymbols symbols;
    symbols.noteheads.push_back(make_head(kOnLine, 4, -1));
    CHECK_FALSE(
        detail::staff_head_pitch(0, symbols, make_context(skeleton::Clef::kUnknown)).has_value());
}

TEST_CASE("T20 assemble: canonical treble staff 校验与 score_doc JSON treble 往返",
          "[assemble][clef][json]") {
    const assemble::ScoreDocument document = treble_document();
    const assemble::ScoreValidation validation = assemble::validate_score(document);
    CHECK(validation.errors.empty());

    const common::Json json = assemble::to_json(document);
    REQUIRE(json["tracks"].is_array());
    REQUIRE(json["tracks"].size() == 2);
    CHECK(json["tracks"][0]["staves"][0]["clef"] == "treble");
    CHECK(json["tracks"][0]["measures"][0]["staves"][0]["clef"] == "treble");
    CHECK(json["tracks"][1]["staves"][0]["clef"] == "bass");

    const auto parsed = assemble::from_json(json);
    REQUIRE(parsed.ok());
    CHECK(parsed.value().tracks[0].staves[0].clef == skeleton::Clef::kTreble);
    CHECK(parsed.value().tracks[0].measures[0].staves[0].clef == skeleton::Clef::kTreble);
    CHECK(parsed.value().tracks[1].staves[0].clef == skeleton::Clef::kBass);
    CHECK(assemble::validate_score(parsed.value()).errors.empty());

    // 未知谱号字面量仍被拒绝（treble 不是通配符）。
    common::Json bad = json;
    bad["tracks"][0]["staves"][0]["clef"] = "soprano";
    CHECK_FALSE(assemble::from_json(bad).ok());
}
