// assemble T18A：canonical track/staff/pitch 模型、v2 JSON 往返、v1 迁移、缺席语义与校验。
#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/common/pitch.hpp"
#include "catch_amalgamated.hpp"

namespace common = aiaomr::common;
namespace assemble = aiaomr::assemble;
namespace skeleton = aiaomr::skeleton;

namespace {

assemble::Beat note_beat(assemble::DurationValue duration, std::vector<assemble::Note> notes) {
    assemble::Beat beat;
    beat.duration = duration;
    beat.notes = std::move(notes);
    return beat;
}

assemble::Beat rest_beat(assemble::DurationValue duration = assemble::DurationValue::kQuarter) {
    assemble::Beat beat;
    beat.duration = duration;
    beat.kind = assemble::BeatKind::kRest;
    return beat;
}

assemble::Note tab_note(int string, int fret, int written_midi, int key_fifths, int staff = 0) {
    assemble::Note note;
    note.string = string;
    note.fret = fret;
    note.kind = assemble::NoteKind::kNormal;
    note.staff = staff;
    note.tab = common::TabPosition{string, fret};
    note.written_pitch = common::pitch_from_midi(written_midi, key_fifths);
    return note;
}

assemble::Note staff_note(int written_midi, int key_fifths = 0, int staff = 0) {
    assemble::Note note;
    note.kind = assemble::NoteKind::kNormal;
    note.staff = staff;
    note.written_pitch = common::pitch_from_midi(written_midi, key_fifths);
    return note;
}

assemble::StaffMeasure staff_measure(skeleton::Clef clef, std::optional<assemble::KeySignature> key,
                                     std::vector<assemble::Beat> beats,
                                     std::vector<assemble::SlurSpan> slurs = {}) {
    assemble::StaffMeasure measure;
    measure.clef = clef;
    measure.key = key;
    measure.beats = std::move(beats);
    measure.slurs = std::move(slurs);
    return measure;
}

// 旧 writer/测试的 header/measures 目标投影：与 target track 的 target staff 同步。
void sync_target_projection(assemble::ScoreDocument& document) {
    REQUIRE(document.target.has_value());
    const assemble::Track* target = nullptr;
    for (const assemble::Track& track : document.tracks) {
        if (track.header.id == document.target->track) {
            target = &track;
            break;
        }
    }
    REQUIRE(target != nullptr);
    REQUIRE((document.target->staff >= 0 &&
             document.target->staff < static_cast<int>(target->staves.size())));
    document.header.string_count = target->header.string_count;
    document.header.tuning = target->header.tuning;
    document.header.fret_count = target->header.fret_count;
    document.header.clef_transpose = target->header.clef_transpose;
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const assemble::StaffMeasure& content =
            target->measures[index].staves[static_cast<std::size_t>(document.target->staff)];
        assemble::Measure& projected = document.measures[index];
        projected.clef = content.clef;
        if (content.key.has_value()) {
            projected.key_fifths = content.key->fifths;
            projected.key_major = content.key->major;
        } else {
            projected.key_fifths = 0;
            projected.key_major = true;
        }
        projected.beats = content.beats;
        projected.slurs = content.slurs;
    }
}

// 3 小节、3 轨：vocal（非目标、第 2 小节缺席）、bass（目标、TAB+写谱音高、换调）、
// piano（双 staff、staff-only）。bass 在 tracks[1]，目标不是首轨。
assemble::ScoreDocument canonical_document() {
    assemble::ScoreDocument document;
    document.header.title = "Track Test";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 100;
    for (int index = 1; index <= 3; ++index) {
        assemble::Measure measure;
        measure.index = index;
        measure.source_index = index;
        measure.time_beats = 4;
        measure.time_beat_type = 4;
        if (index == 1) {
            measure.repeat_open = true;
        }
        if (index == 2) {
            measure.repeat_close = 2;
            measure.repeat_alternative = 1;
        }
        document.measures.push_back(std::move(measure));
    }

    // target bass：4 弦、-12；第 3 小节从 Bb(-2) 换到 D(+2)；第 1 小节带一条 slur。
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
    bass_staff.key = assemble::KeySignature{-2, true};
    bass_staff.key_changes.push_back(assemble::KeyChange{3, 2, true});
    bass.staves.push_back(std::move(bass_staff));
    {
        assemble::TrackMeasure measure;
        measure.measure_index = 1;
        measure.present = true;
        measure.staves.push_back(staff_measure(
            skeleton::Clef::kBass, assemble::KeySignature{-2, true},
            {note_beat(assemble::DurationValue::kQuarter,
                       {tab_note(1, 0, 40, -2)}), // E1 sounding 28 -> written E2
             note_beat(assemble::DurationValue::kQuarter,
                       {tab_note(1, 2, 42, -2)}), // F#2 sounding 30 -> written Gb2 (Bb key)
             rest_beat(), rest_beat()},
            {assemble::SlurSpan{0, 1, assemble::SlurKind::kHammerOn}}));
        bass.measures.push_back(std::move(measure));
    }
    {
        assemble::TrackMeasure measure;
        measure.measure_index = 2;
        measure.present = true;
        measure.staves.push_back(
            staff_measure(skeleton::Clef::kBass, assemble::KeySignature{-2, true},
                          {note_beat(assemble::DurationValue::kQuarter,
                                     {tab_note(4, 0, 55, -2)}), // G2 sounding 43 -> written G3
                           rest_beat(), rest_beat(), rest_beat()}));
        bass.measures.push_back(std::move(measure));
    }
    {
        assemble::TrackMeasure measure;
        measure.measure_index = 3;
        measure.present = true;
        measure.staves.push_back(staff_measure(
            skeleton::Clef::kBass, assemble::KeySignature{2, true},
            {note_beat(assemble::DurationValue::kQuarter,
                       {tab_note(4, 3, 58, 2)}), // A#2 sounding 46 -> written A#3 (D key)
             rest_beat(), rest_beat(), rest_beat()}));
        bass.measures.push_back(std::move(measure));
    }

    // vocal：非目标、staff-only、第 2 小节缺席（present=false，无 staves/beats）。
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
    vocal_staff.clef = skeleton::Clef::kBass;
    vocal_staff.key = assemble::KeySignature{0, true};
    vocal.staves.push_back(std::move(vocal_staff));
    {
        assemble::TrackMeasure measure;
        measure.measure_index = 1;
        measure.present = true;
        measure.staves.push_back(
            staff_measure(skeleton::Clef::kBass, assemble::KeySignature{0, true},
                          {note_beat(assemble::DurationValue::kQuarter, {staff_note(60)}),
                           note_beat(assemble::DurationValue::kQuarter, {staff_note(62)}),
                           rest_beat(), rest_beat()}));
        vocal.measures.push_back(std::move(measure));
    }
    {
        assemble::TrackMeasure measure;
        measure.measure_index = 2;
        measure.present = false;
        vocal.measures.push_back(std::move(measure));
    }
    {
        assemble::TrackMeasure measure;
        measure.measure_index = 3;
        measure.present = true;
        measure.staves.push_back(staff_measure(skeleton::Clef::kBass,
                                               assemble::KeySignature{0, true},
                                               {rest_beat(assemble::DurationValue::kWhole)}));
        vocal.measures.push_back(std::move(measure));
    }

    // piano：一轨两 staff；每个 present 小节的 staves 与 Track.staves 等长。
    assemble::Track piano;
    piano.header.id = "piano";
    piano.header.name = "Piano";
    piano.header.instrument = common::Instrument::kPiano;
    piano.header.transpose_semitones = 0;
    piano.header.string_count = 0;
    piano.header.fret_count = 24;
    piano.header.clef_transpose = 0;
    for (int staff = 0; staff < 2; ++staff) {
        assemble::Staff entry;
        entry.index = staff;
        entry.clef = skeleton::Clef::kBass;
        entry.key = assemble::KeySignature{0, true};
        piano.staves.push_back(std::move(entry));
    }
    for (int index = 1; index <= 3; ++index) {
        assemble::TrackMeasure measure;
        measure.measure_index = index;
        measure.present = true;
        if (index == 1) {
            measure.staves.push_back(
                staff_measure(skeleton::Clef::kBass, assemble::KeySignature{0, true},
                              {note_beat(assemble::DurationValue::kQuarter, {staff_note(72, 0, 0)}),
                               rest_beat(), rest_beat(), rest_beat()}));
            measure.staves.push_back(
                staff_measure(skeleton::Clef::kBass, assemble::KeySignature{0, true},
                              {note_beat(assemble::DurationValue::kQuarter, {staff_note(48, 0, 1)}),
                               rest_beat(), rest_beat(), rest_beat()}));
        } else {
            for (int staff = 0; staff < 2; ++staff) {
                measure.staves.push_back(
                    staff_measure(skeleton::Clef::kBass, assemble::KeySignature{0, true},
                                  {rest_beat(assemble::DurationValue::kWhole)}));
            }
        }
        piano.measures.push_back(std::move(measure));
    }

    document.tracks = {std::move(vocal), std::move(bass), std::move(piano)};
    document.target = assemble::TargetRef{"bass", 0};
    sync_target_projection(document);
    return document;
}

bool has_error_containing(const assemble::ScoreValidation& validation, const std::string& needle) {
    for (const std::string& error : validation.errors) {
        if (error.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool has_warning_containing(const assemble::ScoreValidation& validation,
                            const std::string& needle) {
    for (const std::string& warning : validation.warnings) {
        if (warning.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool has_lossy_code(const assemble::ScoreValidation& validation, const std::string& code) {
    for (const assemble::LossyReason& reason : validation.lossy_reasons) {
        if (reason.code == code) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("pitch: midi/拼写一致性与调号感知回推", "[assemble][pitch]") {
    const auto e2 = common::pitch_from_midi(40, -2);
    REQUIRE(e2.has_value());
    CHECK(e2->step == common::PitchStep::kE);
    CHECK(e2->alter == 0);
    CHECK(e2->octave == 2);
    CHECK(e2->midi == 40);

    // Bb 调：42 = Gb2（不是 F#2）；70 = Bb4；66（调外）按降号方向拼 Gb4。
    const auto gb2 = common::pitch_from_midi(42, -2);
    REQUIRE(gb2.has_value());
    CHECK(gb2->step == common::PitchStep::kG);
    CHECK(gb2->alter == -1);
    CHECK(gb2->octave == 2);
    const auto bb4 = common::pitch_from_midi(70, -2);
    REQUIRE(bb4.has_value());
    CHECK(bb4->step == common::PitchStep::kB);
    CHECK(bb4->alter == -1);
    CHECK(bb4->octave == 4);
    const auto gb4 = common::pitch_from_midi(66, -2);
    REQUIRE(gb4.has_value());
    CHECK(gb4->step == common::PitchStep::kG);
    CHECK(gb4->alter == -1);
    CHECK(gb4->octave == 4);

    // G 调：F# 用调号内升号；显式还原 F（65）拼 F 自然音。
    const auto fs4 = common::pitch_from_midi(66, 1);
    REQUIRE(fs4.has_value());
    CHECK(fs4->step == common::PitchStep::kF);
    CHECK(fs4->alter == 1);
    CHECK(fs4->octave == 4);
    const auto f4 = common::pitch_from_midi(65, 1);
    REQUIRE(f4.has_value());
    CHECK(f4->step == common::PitchStep::kF);
    CHECK(f4->alter == 0);
    CHECK(f4->octave == 4);

    // C# 大调（7 升）的 B#4 = 72：octave 不能按 midi/12-1 直接算。
    const auto bs4 = common::pitch_from_midi(72, 7);
    REQUIRE(bs4.has_value());
    CHECK(bs4->step == common::PitchStep::kB);
    CHECK(bs4->alter == 1);
    CHECK(bs4->octave == 4);
    CHECK(bs4->midi == 72);

    CHECK_FALSE(common::pitch_from_midi(-1, 0).has_value());
    CHECK_FALSE(common::pitch_from_midi(128, 0).has_value());
}

TEST_CASE("assemble canonical: v2 往返保留多轨/staff/写谱音高/缺席/调号变化",
          "[assemble][track][json]") {
    const assemble::ScoreDocument document = canonical_document();
    const assemble::ScoreValidation validation = assemble::validate_score(document);
    CHECK(validation.errors.empty());
    CHECK(validation.warnings.empty());
    CHECK(validation.lossy_reasons.empty());

    const common::Json json = assemble::to_json(document);
    CHECK(json.at("schema_version") == 2);
    REQUIRE(json.at("tracks").size() == 3);
    CHECK(json.at("target").at("track") == "bass");
    CHECK(json.at("target").at("staff") == 0);
    // 顶层 measures 只存共享结构；target 投影不进 v2 JSON。
    CHECK_FALSE(json.at("measures")[0].contains("beats"));
    CHECK_FALSE(json.at("measures")[0].contains("clef"));
    // bass 目标轨：写谱音高 + tab；piano 双 staff；vocal 第 2 小节 present=false。
    const common::Json& bass = json.at("tracks")[1];
    CHECK(bass.at("id") == "bass");
    CHECK(bass.at("name") == "Bass");
    CHECK(bass.at("transpose_semitones") == -12);
    CHECK(bass.at("program") == 33);
    const common::Json& first_note =
        bass.at("measures")[0].at("staves")[0].at("beats")[0].at("notes")[0];
    CHECK(first_note.at("staff") == 0);
    CHECK(first_note.at("pitch").at("step") == "E");
    CHECK(first_note.at("pitch").at("octave") == 2);
    CHECK(first_note.at("pitch").at("midi") == 40);
    CHECK(first_note.at("tab").at("string") == 1);
    CHECK(first_note.at("tab").at("fret") == 0);
    CHECK(bass.at("staves")[0].at("key_changes")[0].at("measure") == 3);
    CHECK(json.at("tracks")[2].at("staves").size() == 2);
    CHECK(json.at("tracks")[0].at("measures")[1].at("present") == false);
    CHECK(json.at("tracks")[0].at("measures")[1].at("staves").empty());

    const auto parsed = assemble::from_json(json);
    REQUIRE(parsed.ok());
    const assemble::ScoreDocument& roundtrip = parsed.value();
    CHECK(assemble::validate_score(roundtrip).errors.empty());
    REQUIRE(roundtrip.tracks.size() == 3);
    // 旧目标投影由 canonical target 重建：header 目标字段 + 目标 beats（含 canonical Note 字段）。
    CHECK(roundtrip.header.string_count == 4);
    CHECK(roundtrip.header.tuning == std::vector<int>({28, 33, 38, 43}));
    CHECK(roundtrip.measures[0].clef == skeleton::Clef::kBass);
    CHECK(roundtrip.measures[0].key_fifths == -2);
    CHECK(roundtrip.measures[2].key_fifths == 2);
    CHECK(roundtrip.measures[0].beats[0].notes[0].tab == (common::TabPosition{1, 0}));
    CHECK(roundtrip.measures[0].slurs.size() == 1);
    // 再写一遍稳定。
    CHECK(assemble::to_json(roundtrip) == json);
}

TEST_CASE("assemble canonical: v1/缺失 schema_version 旧单轨 JSON 迁移到 target-only",
          "[assemble][track][json][legacy]") {
    common::Json v1 = common::Json::parse(R"({
        "schema_version": 1,
        "layer": "writers",
        "header": {"title": "Old", "artist": "A", "tabber": "T", "string_count": 4,
                   "tuning": [28, 33, 38, 43], "fret_count": 24, "clef_transpose": -12,
                   "tempo": 120},
        "measures": [
            {"index": 1, "time": {"beats": 4, "beat_type": 4},
             "key": {"fifths": -2, "major": true}, "clef": "bass",
             "beats": [{"duration": "quarter", "dotted": false, "kind": "normal",
                        "notes": [{"string": 1, "fret": 0, "type": "normal", "ghost": false}]},
                       {"duration": "quarter", "kind": "rest", "notes": []},
                       {"duration": "quarter", "kind": "rest", "notes": []},
                       {"duration": "quarter", "kind": "rest", "notes": []}]}
        ]
    })");
    const auto parsed = assemble::from_json(v1);
    REQUIRE(parsed.ok());
    const assemble::ScoreDocument& document = parsed.value();
    const assemble::ScoreValidation validation = assemble::validate_score(document);
    CHECK(validation.errors.empty());
    CHECK(validation.warnings.empty());
    REQUIRE(document.tracks.size() == 1);
    REQUIRE(document.target.has_value());
    CHECK(document.target->track == "bass");
    CHECK(document.target->staff == 0);
    CHECK(document.tracks[0].header.id == "bass");
    CHECK(document.tracks[0].header.name == "Bass");
    CHECK(document.tracks[0].header.instrument == common::Instrument::kBass);
    CHECK(document.tracks[0].header.transpose_semitones == -12);
    CHECK(document.tracks[0].header.clef_transpose == -12);
    REQUIRE(document.tracks[0].staves.size() == 1);
    CHECK(document.tracks[0].staves[0].key == (assemble::KeySignature{-2, true}));
    CHECK(document.measures[0].clef == skeleton::Clef::kBass);
    CHECK(document.measures[0].key_fifths == -2);
    CHECK(document.measures[0].beats.size() == 4);
    const assemble::Note& note = document.measures[0].beats[0].notes[0];
    CHECK(note.staff == 0);
    CHECK(note.tab == (common::TabPosition{1, 0}));
    CHECK(note.string == 1);
    CHECK(note.fret == 0);
    CHECK(note.written_pitch == (common::Pitch{common::PitchStep::kE, 0, 2, 40}));
    // v2 写出后再读一致。
    const auto again = assemble::from_json(assemble::to_json(document));
    REQUIRE(again.ok());
    CHECK(assemble::to_json(again.value()) == assemble::to_json(document));

    // 缺失 schema_version 按 v1 兼容读取。
    v1.erase("schema_version");
    const auto missing = assemble::from_json(v1);
    REQUIRE(missing.ok());
    REQUIRE(missing.value().tracks.size() == 1);
    CHECK(missing.value().tracks[0].header.id == "bass");
}

TEST_CASE("assemble canonical: 缺席/目标/对齐/一致性校验", "[assemble][track][validate]") {
    SECTION("target 缺席是错误；非目标 present=false 正常") {
        assemble::ScoreDocument document = canonical_document();
        CHECK(assemble::validate_score(document).errors.empty());
        assemble::Track& bass = document.tracks[1];
        bass.measures[1].present = false;
        bass.measures[1].staves.clear();
        const auto validation = assemble::validate_score(document);
        CHECK(has_error_containing(validation, "target track 缺席"));
    }
    SECTION("present=false 不得带 staves/beats") {
        assemble::ScoreDocument document = canonical_document();
        assemble::TrackMeasure& absent = document.tracks[0].measures[1];
        absent.staves.push_back(
            staff_measure(skeleton::Clef::kBass, assemble::KeySignature{0, true}, {}));
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "present=false 但 staves 非空"));
    }
    SECTION("measure_index 必须对齐全局小节号") {
        assemble::ScoreDocument document = canonical_document();
        document.tracks[0].measures[0].measure_index = 9;
        CHECK(has_error_containing(assemble::validate_score(document), "measure_index 应为 1"));
    }
    SECTION("target 缺失/staff 越界") {
        assemble::ScoreDocument document = canonical_document();
        document.target.reset();
        CHECK(has_error_containing(assemble::validate_score(document), "target 缺失"));
        document = canonical_document();
        document.target = assemble::TargetRef{"bass", 3};
        CHECK(has_error_containing(assemble::validate_score(document), "target staff 3 越界"));
        document = canonical_document();
        document.target = assemble::TargetRef{"nope", 0};
        CHECK(has_error_containing(assemble::validate_score(document), "不存在"));
    }
    SECTION("effective clef/key 必须与 Staff 初始+变化一致") {
        assemble::ScoreDocument document = canonical_document();
        document.tracks[1].measures[2].staves[0].key = assemble::KeySignature{-2, true};
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "key 与 Staff 初始/变化不一致"));
        document = canonical_document();
        document.tracks[1].measures[0].staves[0].clef = skeleton::Clef::kUnknown;
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "clef 与 Staff 初始/变化不一致"));
    }
    SECTION("key_changes 必须从 1 起严格递增") {
        assemble::ScoreDocument document = canonical_document();
        document.tracks[1].staves[0].key_changes = {assemble::KeyChange{3, 2, true},
                                                    assemble::KeyChange{3, 0, true}};
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "key_changes 的 measure 必须从 1 起严格递增"));
    }
    SECTION("双 staff 轨缺 staff 内容/note.staff 不一致报错") {
        assemble::ScoreDocument document = canonical_document();
        document.tracks[2].measures[0].staves[1].beats[0].notes[0].staff = 0;
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "note.staff=0 与所在 staff 1 不一致"));
    }
}

TEST_CASE("assemble canonical: 写谱音高/移调/TAB 交叉校验", "[assemble][track][pitch][validate]") {
    SECTION("Pitch midi 与拼写不一致") {
        assemble::ScoreDocument document = canonical_document();
        document.tracks[1].measures[0].staves[0].beats[0].notes[0].written_pitch->midi = 41;
        CHECK(has_error_containing(assemble::validate_score(document), "written_pitch midi=41"));
    }
    SECTION("TAB 发声音高 = written + transpose") {
        assemble::ScoreDocument document = canonical_document();
        document.tracks[1].measures[0].staves[0].beats[0].notes[0].written_pitch =
            common::pitch_from_midi(52, -2); // E3: 52-12=40 != TAB 28
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "tab 发声音高 28 != written_midi+transpose 40"));
    }
    SECTION("非 TAB 轨 note 带 tab / 无 tab 的 mirror 非 0 报错") {
        assemble::ScoreDocument document = canonical_document();
        assemble::Note& note = document.tracks[0].measures[0].staves[0].beats[0].notes[0];
        note.tab = common::TabPosition{1, 0};
        note.string = 1;
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "staff-only 轨 note 不应带 tab"));
        document = canonical_document();
        assemble::Note& target_note = document.tracks[1].measures[0].staves[0].beats[0].notes[0];
        target_note.tab.reset();
        target_note.string = 0;
        target_note.fret = 0;
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "有 TAB 网格的轨 note 缺 tab"));
    }
    SECTION("tab 越界/品位越界") {
        assemble::ScoreDocument document = canonical_document();
        assemble::Note& note = document.tracks[1].measures[0].staves[0].beats[0].notes[0];
        note.tab = common::TabPosition{5, 0};
        note.string = 5;
        CHECK(has_error_containing(assemble::validate_score(document), "弦号 5 越界"));
        document = canonical_document();
        assemble::Note& fret_note = document.tracks[1].measures[0].staves[0].beats[0].notes[0];
        fret_note.tab->fret = 25;
        fret_note.fret = 25;
        CHECK(has_error_containing(assemble::validate_score(document), "品位 25 越界"));
    }
    SECTION("非 TAB 音的发声音高越界") {
        assemble::ScoreDocument document = canonical_document();
        document.tracks[0].header.transpose_semitones = -100;
        CHECK(has_error_containing(assemble::validate_score(document), "发声音高 -40 越界"));
    }
}

TEST_CASE("assemble canonical: 旧目标投影一致性校验（可选投影）", "[assemble][track][validate]") {
    SECTION("投影 beats/header 与 target 不一致报错") {
        assemble::ScoreDocument document = canonical_document();
        document.measures[0].beats[0].notes[0].fret = 2; // 只改旧投影
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "target projection: measure 1 beats"));
        document = canonical_document();
        document.header.string_count = 5;
        CHECK(has_error_containing(assemble::validate_score(document),
                                   "target projection: header.string_count"));
    }
    SECTION("完全未填充的 canonical-only 文档：跳过投影校验，仍是合法模型") {
        assemble::ScoreDocument document = canonical_document();
        document.header.string_count = 0;
        document.header.tuning.clear();
        document.header.fret_count = 24;
        document.header.clef_transpose = -12;
        for (assemble::Measure& measure : document.measures) {
            measure.beats.clear();
            measure.slurs.clear();
            measure.clef = skeleton::Clef::kUnknown;
            measure.key_fifths = 0;
            measure.key_major = true;
        }
        const assemble::ScoreValidation validation = assemble::validate_score(document);
        CHECK(validation.errors.empty());
        // to_json 从 tracks 写 canonical；from_json 重建旧投影。
        const auto parsed = assemble::from_json(assemble::to_json(document));
        REQUIRE(parsed.ok());
        CHECK(parsed.value().header.string_count == 4);
        CHECK(parsed.value().measures[0].beats.size() == 4);
    }
    SECTION("target staff 上 unknown key（null）≠ fifths 0，旧投影 key 跳过比对") {
        assemble::ScoreDocument document = canonical_document();
        document.tracks[1].staves[0].key.reset();
        document.tracks[1].staves[0].key_changes.clear();
        for (assemble::TrackMeasure& measure : document.tracks[1].measures) {
            measure.staves[0].key.reset();
        }
        const assemble::ScoreValidation validation = assemble::validate_score(document);
        CHECK(validation.errors.empty());
        const common::Json json = assemble::to_json(document);
        CHECK(json.at("tracks")[1].at("staves")[0].at("key").is_null());
        const auto parsed = assemble::from_json(json);
        REQUIRE(parsed.ok());
        CHECK_FALSE(parsed.value().tracks[1].staves[0].key.has_value());
        CHECK_FALSE(parsed.value().tracks[1].measures[0].staves[0].key.has_value());
    }
}

TEST_CASE("assemble canonical: 写入轨选择只统计所选轨（非目标占位不计 target lossy）",
          "[assemble][track][validate]") {
    assemble::ScoreDocument document = canonical_document();
    // vocal 第 2 小节改为 present 但空 beats（T17 内容未填的占位形态）。
    assemble::TrackMeasure& placeholder = document.tracks[0].measures[1];
    placeholder.present = true;
    placeholder.staves.push_back(
        staff_measure(skeleton::Clef::kBass, assemble::KeySignature{0, true}, {}));
    const assemble::ScoreValidation target_only = assemble::validate_score(document);
    CHECK(target_only.errors.empty());
    CHECK(target_only.warnings.empty());
    CHECK(target_only.lossy_reasons.empty());
    CHECK(target_only.incomplete_beats == 0);

    const std::vector<common::TrackId> vocal_only{"vocal"};
    const assemble::ScoreValidation vocal =
        assemble::validate_score(document, std::span<const common::TrackId>(vocal_only));
    CHECK(vocal.errors.empty());
    CHECK(has_lossy_code(vocal, "empty_measure"));
    CHECK(has_warning_containing(vocal, "track 'vocal' staff 0: measure 2: 没有 beat（空小节）"));

    const std::vector<common::TrackId> both{"bass", "vocal", "piano"};
    const assemble::ScoreValidation all =
        assemble::validate_score(document, std::span<const common::TrackId>(both));
    CHECK(all.errors.empty());
    CHECK(has_lossy_code(all, "empty_measure"));
    const std::vector<common::TrackId> unknown{"nope"};
    const assemble::ScoreValidation unknown_result =
        assemble::validate_score(document, std::span<const common::TrackId>(unknown));
    CHECK(has_error_containing(unknown_result, "write_tracks: 未知 track 'nope'"));
}

TEST_CASE("assemble canonical: 目标-only 校验 warnings/lossy 与旧单轨路径一致",
          "[assemble][track][validate][legacy]") {
    // 旧单轨文档：m1 三拍（时值缺口）、m2 空小节、m3 空拍占位 + 三拍休止。
    assemble::ScoreDocument legacy;
    legacy.header.title = "Legacy";
    legacy.header.string_count = 4;
    legacy.header.tuning = {28, 33, 38, 43};
    legacy.header.fret_count = 24;
    legacy.header.clef_transpose = -12;
    legacy.header.tempo = 120;
    for (int index = 1; index <= 3; ++index) {
        assemble::Measure measure;
        measure.index = index;
        measure.source_index = index;
        measure.time_beats = 4;
        measure.time_beat_type = 4;
        measure.clef = skeleton::Clef::kBass;
        legacy.measures.push_back(std::move(measure));
    }
    for (int fret = 0; fret < 3; ++fret) {
        legacy.measures[0].beats.push_back(
            note_beat(assemble::DurationValue::kQuarter, {assemble::Note{1, fret, {}, false, {}}}));
    }
    assemble::Beat empty;
    empty.duration = assemble::DurationValue::kQuarter;
    empty.kind = assemble::BeatKind::kEmpty;
    empty.text = "?";
    legacy.measures[2].beats.push_back(empty);
    for (int count = 0; count < 3; ++count) {
        legacy.measures[2].beats.push_back(rest_beat());
    }
    const assemble::ScoreValidation old_validation = assemble::validate_score(legacy);
    CHECK(old_validation.errors.empty());
    REQUIRE_FALSE(old_validation.warnings.empty());

    const auto migrated = assemble::from_json(assemble::to_json(legacy));
    REQUIRE(migrated.ok());
    REQUIRE(migrated.value().tracks.size() == 1);
    const assemble::ScoreValidation new_validation = assemble::validate_score(migrated.value());
    CHECK(new_validation.errors == old_validation.errors);
    CHECK(new_validation.warnings == old_validation.warnings);
    CHECK(new_validation.incomplete_beats == old_validation.incomplete_beats);
    REQUIRE(new_validation.lossy_reasons.size() == old_validation.lossy_reasons.size());
    for (std::size_t index = 0; index < new_validation.lossy_reasons.size(); ++index) {
        CHECK(new_validation.lossy_reasons[index].code == old_validation.lossy_reasons[index].code);
        CHECK(new_validation.lossy_reasons[index].message ==
              old_validation.lossy_reasons[index].message);
    }
}

TEST_CASE("assemble canonical: v2 坏 JSON 返回 E_WRITE", "[assemble][track][json][error]") {
    const assemble::ScoreDocument document = canonical_document();
    const common::Json good = assemble::to_json(document);
    auto rejected = [](const common::Json& json) {
        const auto parsed = assemble::from_json(json);
        REQUIRE_FALSE(parsed.ok());
        CHECK(parsed.error().code == common::ErrorCode::kWriteFailed);
    };
    SECTION("schema_version 未知") {
        common::Json bad = good;
        bad["schema_version"] = 3;
        rejected(bad);
    }
    SECTION("v2 缺 tracks/target") {
        common::Json bad = good;
        bad.erase("tracks");
        rejected(bad);
        bad = good;
        bad.erase("target");
        rejected(bad);
    }
    SECTION("未知 pitch step / midi 不一致") {
        common::Json bad = good;
        bad["tracks"][1]["measures"][0]["staves"][0]["beats"][0]["notes"][0]["pitch"]["step"] = "H";
        rejected(bad);
        bad = good;
        bad["tracks"][1]["measures"][0]["staves"][0]["beats"][0]["notes"][0]["pitch"]["midi"] = 41;
        rejected(bad);
    }
    SECTION("canonical note 缺 staff/pitch") {
        common::Json bad = good;
        bad["tracks"][1]["measures"][0]["staves"][0]["beats"][0]["notes"][0].erase("staff");
        rejected(bad);
        bad = good;
        bad["tracks"][1]["measures"][0]["staves"][0]["beats"][0]["notes"][0].erase("pitch");
        rejected(bad);
    }
    SECTION("未知 key/clef 枚举") {
        common::Json bad = good;
        bad["tracks"][1]["measures"][0]["staves"][0]["clef"] = "alto";
        rejected(bad);
        bad = good;
        bad["tracks"][1]["staves"][0]["clef"] = "alto";
        rejected(bad);
    }
    SECTION("未知键忽略") {
        common::Json extra = good;
        extra["extra_key"] = 1;
        extra["tracks"][0]["extra"] = "x";
        const auto parsed = assemble::from_json(extra);
        REQUIRE(parsed.ok());
    }
}

TEST_CASE("assemble canonical: voice 2/3 也按声部校验（kEmpty/带音符休止/时值）",
          "[assemble][track][validate][voice]") {
    // 目标 bass 第 1 小节追加 voice 2/3 的拍：kEmpty 必须计入 incomplete_beats，带音符的休止
    // 必须报 error，voice 时值不足必须记 duration lossy（此前只校验 voice 0/1）。
    assemble::ScoreDocument document = canonical_document();
    std::vector<assemble::Beat>& beats = document.tracks[1].measures[0].staves[0].beats;
    assemble::Beat empty;
    empty.duration = assemble::DurationValue::kQuarter;
    empty.kind = assemble::BeatKind::kEmpty;
    empty.voice = 2;
    beats.push_back(empty);
    assemble::Beat bad_rest = rest_beat();
    bad_rest.voice = 3;
    bad_rest.notes.push_back(tab_note(1, 0, 40, -2));
    beats.push_back(bad_rest);

    const assemble::ScoreValidation validation = assemble::validate_score(document);
    CHECK(validation.incomplete_beats == 1);
    CHECK(std::any_of(validation.errors.begin(), validation.errors.end(),
                      [](const std::string& error) {
                          return error.find("rest beat 不应带音符") != std::string::npos;
                      }));
    CHECK(std::any_of(validation.lossy_reasons.begin(), validation.lossy_reasons.end(),
                      [](const assemble::LossyReason& reason) {
                          return reason.code == "duration_sum_mismatch";
                      }));
}

TEST_CASE("assemble canonical: 8 弦 TAB 的跨弦 tie 与同拍同弦重复按 string_count 覆盖",
          "[assemble][track][validate][strings]") {
    const auto has_error = [](const assemble::ScoreValidation& validation, const char* needle) {
        return std::any_of(
            validation.errors.begin(), validation.errors.end(),
            [needle](const std::string& error) { return error.find(needle) != std::string::npos; });
    };
    const std::vector<int> tuning8 = {28, 33, 38, 43, 48, 53, 57, 62};

    // 跨弦 tie：string 8 普通音 → 同弦同品 tie 必须成立（硬编码 1..7 时会报找不到前音）。
    assemble::ScoreDocument tie_doc = canonical_document();
    assemble::Track& tie_track = tie_doc.tracks[1];
    tie_track.header.string_count = 8;
    tie_track.header.tuning = tuning8;
    std::vector<assemble::Beat>& tie_beats = tie_track.measures[0].staves[0].beats;
    tie_beats[0] = note_beat(assemble::DurationValue::kQuarter, {tab_note(8, 5, 79, -2)});
    tie_beats[1] = note_beat(assemble::DurationValue::kQuarter, {tab_note(8, 5, 79, -2)});
    tie_beats[1].notes[0].kind = assemble::NoteKind::kTie;
    sync_target_projection(tie_doc);
    const assemble::ScoreValidation tie_validation = assemble::validate_score(tie_doc);
    CHECK_FALSE(has_error(tie_validation, "tie 找不到同弦前一个音"));

    // 同拍同弦重复：string 8 两个音必须被检出。
    assemble::ScoreDocument dup_doc = canonical_document();
    assemble::Track& dup_track = dup_doc.tracks[1];
    dup_track.header.string_count = 8;
    dup_track.header.tuning = tuning8;
    std::vector<assemble::Beat>& dup_beats = dup_track.measures[0].staves[0].beats;
    dup_beats[0] = note_beat(assemble::DurationValue::kQuarter,
                             {tab_note(8, 5, 79, -2), tab_note(8, 7, 81, -2)});
    sync_target_projection(dup_doc);
    const assemble::ScoreValidation dup_validation = assemble::validate_score(dup_doc);
    CHECK(has_error(dup_validation, "同拍同弦重复"));
}
