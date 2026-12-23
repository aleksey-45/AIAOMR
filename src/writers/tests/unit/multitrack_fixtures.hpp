#pragma once

// writers T19D 测试夹具：canonical track 文档构造器，以及 PyGuitarPro oracle golden 的等价
// 文档（dev-only；golden 由 build/tmp/t19d_verify/make_goldens.py 生成并读回校验）。

#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::test_support::t19d {

namespace common = aiaomr::common;
namespace assemble = aiaomr::assemble;
namespace skeleton = aiaomr::skeleton;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

inline constexpr auto kQuarter = assemble::DurationValue::kQuarter;
inline constexpr auto kHalf = assemble::DurationValue::kHalf;
inline constexpr auto kWhole = assemble::DurationValue::kWhole;
inline constexpr auto kEighth = assemble::DurationValue::kEighth;
inline constexpr auto kSixteenth = assemble::DurationValue::kSixteenth;
inline constexpr auto kBassClef = skeleton::Clef::kBass;

inline assemble::Beat note_beat(assemble::DurationValue duration,
                                std::vector<assemble::Note> notes) {
    assemble::Beat beat;
    beat.duration = duration;
    beat.notes = std::move(notes);
    return beat;
}

inline assemble::Beat rest_beat(assemble::DurationValue duration = kQuarter) {
    assemble::Beat beat;
    beat.duration = duration;
    beat.kind = assemble::BeatKind::kRest;
    return beat;
}

// TAB 轨 note：written = sounding + 12（transpose -12）由调用方给出写谱 MIDI。
inline assemble::Note tab_note(int string, int fret, int written_midi, int key_fifths) {
    assemble::Note note;
    note.string = string;
    note.fret = fret;
    note.kind = assemble::NoteKind::kNormal;
    note.tab = common::TabPosition{string, fret};
    note.written_pitch = common::pitch_from_midi(written_midi, key_fifths);
    return note;
}

inline assemble::Note staff_note(int written_midi, int key_fifths = 0,
                                 assemble::NoteKind kind = assemble::NoteKind::kNormal) {
    assemble::Note note;
    note.kind = kind;
    note.written_pitch = common::pitch_from_midi(written_midi, key_fifths);
    return note;
}

inline assemble::StaffMeasure staff_measure(skeleton::Clef clef,
                                            std::optional<assemble::KeySignature> key,
                                            std::vector<assemble::Beat> beats,
                                            std::vector<assemble::SlurSpan> slurs = {}) {
    assemble::StaffMeasure measure;
    measure.clef = clef;
    measure.key = key;
    measure.beats = std::move(beats);
    measure.slurs = std::move(slurs);
    return measure;
}

inline assemble::TrackMeasure present_measure(int index, std::optional<assemble::KeySignature> key,
                                              std::vector<assemble::Beat> beats,
                                              std::vector<assemble::SlurSpan> slurs = {}) {
    assemble::TrackMeasure measure;
    measure.measure_index = index;
    measure.present = true;
    measure.staves.push_back(staff_measure(kBassClef, key, std::move(beats), std::move(slurs)));
    return measure;
}

inline assemble::TrackMeasure absent_measure(int index) {
    assemble::TrackMeasure measure;
    measure.measure_index = index;
    measure.present = false;
    return measure;
}

// 共享物理小节（index/source/time；key/clef 在 canonical 里是 per-staff）。
inline assemble::Measure shared_measure(int index, int time_beats = 4, int time_beat_type = 4) {
    assemble::Measure measure;
    measure.index = index;
    measure.source_index = index;
    measure.time_beats = time_beats;
    measure.time_beat_type = time_beat_type;
    return measure;
}

inline assemble::TrackHeader make_header(std::string id, std::string name,
                                         common::Instrument instrument, int transpose,
                                         int string_count, std::vector<int> tuning, int fret_count,
                                         int clef_transpose, std::optional<int> program) {
    assemble::TrackHeader header;
    header.id = std::move(id);
    header.name = std::move(name);
    header.instrument = instrument;
    header.transpose_semitones = transpose;
    header.string_count = string_count;
    header.tuning = std::move(tuning);
    header.fret_count = fret_count;
    header.clef_transpose = clef_transpose;
    header.program = program;
    return header;
}

// 目标 bass 轨：TAB 4 弦、transpose -12、clef_transpose -12、program 33（旧 golden 口径）。
inline assemble::Track
make_tab_track(std::string id, std::string name, std::vector<int> tuning,
               assemble::KeySignature key, std::vector<assemble::TrackMeasure> measures,
               int key_change_measure = 0,
               std::optional<assemble::KeySignature> changed_key = std::nullopt) {
    assemble::Track track;
    const int string_count = static_cast<int>(tuning.size());
    track.header = make_header(std::move(id), std::move(name), common::Instrument::kBass, -12,
                               string_count, std::move(tuning), 24, -12, 33);
    assemble::Staff staff;
    staff.index = 0;
    staff.clef = kBassClef;
    staff.key = key;
    if (key_change_measure > 0 && changed_key.has_value()) {
        staff.key_changes.push_back(
            assemble::KeyChange{key_change_measure, changed_key->fifths, changed_key->major});
    }
    track.staves.push_back(std::move(staff));
    track.measures = std::move(measures);
    return track;
}

// staff-only 轨（string_count=0、tuning 空、tab 空；writer 投影到虚拟 7 弦网格）。
inline assemble::Track
make_staff_track(std::string id, std::string name, common::Instrument instrument, int transpose,
                 std::optional<assemble::KeySignature> key,
                 std::vector<assemble::TrackMeasure> measures, int key_change_measure = 0,
                 std::optional<assemble::KeySignature> changed_key = std::nullopt,
                 std::optional<int> program = std::nullopt) {
    assemble::Track track;
    track.header =
        make_header(std::move(id), std::move(name), instrument, transpose, 0, {}, 24, 0, program);
    assemble::Staff staff;
    staff.index = 0;
    staff.clef = kBassClef;
    staff.key = key;
    if (key_change_measure > 0 && changed_key.has_value()) {
        staff.key_changes.push_back(
            assemble::KeyChange{key_change_measure, changed_key->fifths, changed_key->major});
    }
    track.staves.push_back(std::move(staff));
    track.measures = std::move(measures);
    return track;
}

inline assemble::ScoreDocument legacy_minimal_document() {
    assemble::ScoreDocument document;
    document.header.title = "Test";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;
    assemble::Measure first;
    first.index = 1;
    first.time_beats = 4;
    first.time_beat_type = 4;
    first.beats.push_back(note_beat(kQuarter, {assemble::Note{1, 3}}));
    assemble::Measure second;
    second.index = 2;
    second.time_beats = 4;
    second.time_beat_type = 4;
    second.beats.push_back(rest_beat(kWhole));
    document.measures = {first, second};
    return document;
}

inline assemble::ScoreDocument canonical_minimal_document() {
    assemble::ScoreDocument document;
    document.header.title = "Test";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 120;
    document.measures = {shared_measure(1), shared_measure(2)};
    const assemble::KeySignature c_major{0, true};
    assemble::Track bass =
        make_tab_track("bass", "Bass", {28, 33, 38, 43}, c_major,
                       {present_measure(1, c_major, {note_beat(kQuarter, {tab_note(1, 3, 43, 0)})}),
                        present_measure(2, c_major, {rest_beat(kWhole)})});
    document.tracks = {std::move(bass)};
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

// T25 双谱表（上 treble / 下 bass）keys 轨 + 目标 bass；PyGuitarPro 等价 golden 见
// build/tmp/t19d_verify/make_twostaff_golden.py。keys 的 m1 voice1=staff0，voice2=staff1；
// m2 两谱表各整小节休止；bass 同旧目标口径（TAB 4 弦）。
inline assemble::ScoreDocument two_staff_document() {
    assemble::ScoreDocument document;
    document.header.title = "TwoStaffGolden";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 100;
    document.measures = {shared_measure(1), shared_measure(2)};
    const assemble::KeySignature c_major{0, true};
    assemble::Track keys;
    keys.header =
        make_header("keys", "Keys", common::Instrument::kKeys, 0, 0, {}, 24, 0, std::nullopt);
    assemble::Staff upper;
    upper.index = 0;
    upper.clef = skeleton::Clef::kTreble;
    upper.key = c_major;
    assemble::Staff lower;
    lower.index = 1;
    lower.clef = kBassClef;
    lower.key = c_major;
    keys.staves = {upper, lower};
    assemble::TrackMeasure keys_m1;
    keys_m1.measure_index = 1;
    keys_m1.present = true;
    keys_m1.staves.push_back(
        staff_measure(skeleton::Clef::kTreble, c_major,
                      {note_beat(kQuarter, {staff_note(72)}), note_beat(kQuarter, {staff_note(64)}),
                       rest_beat(kQuarter), rest_beat(kQuarter)}));
    assemble::Note low_note = staff_note(48);
    low_note.staff = 1;
    keys_m1.staves.push_back(
        staff_measure(kBassClef, c_major,
                      {note_beat(kQuarter, {low_note}), rest_beat(kQuarter), rest_beat(kHalf)}));
    assemble::TrackMeasure keys_m2;
    keys_m2.measure_index = 2;
    keys_m2.present = true;
    keys_m2.staves.push_back(staff_measure(skeleton::Clef::kTreble, c_major, {rest_beat(kWhole)}));
    keys_m2.staves.push_back(staff_measure(kBassClef, c_major, {rest_beat(kWhole)}));
    keys.measures = {std::move(keys_m1), std::move(keys_m2)};
    assemble::Track bass = make_tab_track(
        "bass", "Bass", {28, 33, 38, 43}, c_major,
        {present_measure(1, c_major,
                         {note_beat(kQuarter, {tab_note(1, 0, 40, 0)}), rest_beat(kQuarter),
                          rest_beat(kQuarter), rest_beat(kQuarter)}),
         present_measure(2, c_major, {rest_beat(kWhole)})});
    document.tracks = {std::move(keys), std::move(bass)};
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

inline assemble::ScoreDocument legacy_features_document() {
    assemble::ScoreDocument document;
    document.header.title = "TestScore";
    document.header.artist = "AIAOMR";
    document.header.string_count = 5;
    document.header.tuning = {23, 28, 33, 38, 43}; // B0 E1 A1 D2 G2
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 96;

    assemble::Measure first;
    first.index = 1;
    first.repeat_open = true;
    assemble::Beat dotted = note_beat(kEighth, {assemble::Note{1, 3}});
    dotted.dotted = true;
    assemble::Beat sixteenth = note_beat(
        kSixteenth,
        {assemble::Note{2,
                        5,
                        assemble::NoteKind::kNormal,
                        false,
                        {assemble::SlideKind::kOutUpwards, assemble::SlideKind::kIntoFromBelow}}});
    assemble::Beat ghost =
        note_beat(kQuarter, {assemble::Note{3, 7, assemble::NoteKind::kNormal, true, {}},
                             assemble::Note{4, 9, assemble::NoteKind::kNormal, false, {}}});
    first.beats = {dotted, sixteenth, ghost, rest_beat(kHalf)};

    assemble::Measure second;
    second.index = 2;
    assemble::Beat attack = note_beat(kQuarter, {assemble::Note{3, 9}});
    assemble::Beat tied = note_beat(kQuarter, {assemble::Note{3, 9, assemble::NoteKind::kTie}});
    assemble::Beat dead = note_beat(kQuarter, {assemble::Note{4, 0, assemble::NoteKind::kDead}});
    second.beats = {attack, tied, dead, rest_beat()};

    assemble::Measure third;
    third.index = 3;
    third.time_beats = 3;
    third.key_fifths = -2; // Bb major
    third.repeat_close = 2;
    third.repeat_alternative = 1;
    third.beats = {note_beat(kHalf, {assemble::Note{5, 12}}), rest_beat()};

    assemble::Measure fourth;
    fourth.index = 4;
    fourth.time_beats = 6;
    fourth.time_beat_type = 8;
    fourth.key_fifths = -2;
    assemble::Beat dotted_quarter = note_beat(kQuarter, {assemble::Note{1, 0}});
    dotted_quarter.dotted = true;
    assemble::Beat dotted_rest = rest_beat();
    dotted_rest.dotted = true;
    fourth.beats = {dotted_quarter, dotted_rest};

    document.measures = {first, second, third, fourth};
    return document;
}

inline assemble::ScoreDocument canonical_features_document() {
    assemble::ScoreDocument document;
    document.header.title = "TestScore";
    document.header.artist = "AIAOMR";
    document.header.tempo = 96;
    assemble::Measure first = shared_measure(1);
    first.repeat_open = true;
    assemble::Measure second = shared_measure(2);
    assemble::Measure third = shared_measure(3, 3, 4);
    third.repeat_close = 2;
    third.repeat_alternative = 1;
    assemble::Measure fourth = shared_measure(4, 6, 8);
    document.measures = {first, second, third, fourth};
    const assemble::KeySignature c_major{0, true};
    const assemble::KeySignature bb_major{-2, true};

    assemble::Beat dotted = note_beat(kEighth, {tab_note(1, 3, 38, 0)});
    dotted.dotted = true;
    assemble::Note slide_note = tab_note(2, 5, 45, 0);
    slide_note.slides = {assemble::SlideKind::kOutUpwards, assemble::SlideKind::kIntoFromBelow};
    assemble::Beat sixteenth = note_beat(kSixteenth, {slide_note});
    assemble::Note ghost_note = tab_note(3, 7, 52, 0);
    ghost_note.ghost = true;
    assemble::Beat ghost = note_beat(kQuarter, {ghost_note, tab_note(4, 9, 59, 0)});
    assemble::Beat attack = note_beat(kQuarter, {tab_note(3, 9, 54, 0)});
    assemble::Note tied_note = tab_note(3, 9, 54, 0);
    tied_note.kind = assemble::NoteKind::kTie;
    assemble::Beat tied = note_beat(kQuarter, {tied_note});
    assemble::Note dead_note = tab_note(4, 0, 50, 0);
    dead_note.kind = assemble::NoteKind::kDead;
    assemble::Beat dead = note_beat(kQuarter, {dead_note});
    assemble::Beat dotted_quarter = note_beat(kQuarter, {tab_note(1, 0, 35, -2)});
    dotted_quarter.dotted = true;
    assemble::Beat dotted_rest = rest_beat();
    dotted_rest.dotted = true;

    assemble::Track bass = make_tab_track(
        "bass", "Bass", {23, 28, 33, 38, 43}, c_major,
        {present_measure(1, c_major, {dotted, sixteenth, ghost, rest_beat(kHalf)}),
         present_measure(2, c_major, {attack, tied, dead, rest_beat()}),
         present_measure(3, bb_major, {note_beat(kHalf, {tab_note(5, 12, 67, -2)}), rest_beat()}),
         present_measure(4, bb_major, {dotted_quarter, dotted_rest})},
        3, bb_major);
    document.tracks = {std::move(bass)};
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

inline assemble::ScoreDocument legacy_slur_document(bool slide_pair, bool shifted_span) {
    assemble::ScoreDocument document;
    document.header.title = "Test";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;
    assemble::Measure measure;
    measure.index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    for (int beat = 0; beat < 4; ++beat) {
        assemble::Note note{1, beat};
        if (slide_pair && beat == 0) {
            note.slides = {assemble::SlideKind::kLegatoSlideTo};
        }
        measure.beats.push_back(note_beat(kQuarter, {note}));
    }
    measure.slurs = {assemble::SlurSpan{shifted_span ? 1 : 0, 2, assemble::SlurKind::kSlur}};
    document.measures = {measure};
    return document;
}

inline assemble::ScoreDocument canonical_slur_document(bool slide_pair, bool shifted_span) {
    assemble::ScoreDocument document;
    document.header.title = "Test";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 120;
    document.measures = {shared_measure(1)};
    const assemble::KeySignature c_major{0, true};
    std::vector<assemble::Beat> beats;
    for (int beat = 0; beat < 4; ++beat) {
        assemble::Note note = tab_note(1, beat, 40 + beat, 0);
        if (slide_pair && beat == 0) {
            note.slides = {assemble::SlideKind::kLegatoSlideTo};
        }
        beats.push_back(note_beat(kQuarter, {note}));
    }
    assemble::Track bass = make_tab_track(
        "bass", "Bass", {28, 33, 38, 43}, c_major,
        {present_measure(1, c_major, std::move(beats),
                         {assemble::SlurSpan{shifted_span ? 1 : 0, 2, assemble::SlurKind::kSlur}})},
        0, std::nullopt);
    document.tracks = {std::move(bass)};
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

// 3 轨 golden：Bass(TAB, target) + Vocal(staff-only, chord + tie) + Trumpet(staff-only, -2)。
// 与 build/tmp/t19d_verify/make_goldens.py 的 build_multitrack3 等价。
inline assemble::ScoreDocument multi_document() {
    assemble::ScoreDocument document;
    document.header.title = "MultiGolden";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 100;
    assemble::Measure first = shared_measure(1);
    first.repeat_open = true;
    assemble::Measure second = shared_measure(2);
    second.repeat_close = 2;
    second.barline = assemble::BarlineStyle::kDouble;
    document.measures = {first, second};
    const assemble::KeySignature c_major{0, true};
    const assemble::KeySignature bb_major{-2, true};
    const assemble::KeySignature d_major{2, true};

    assemble::Track bass =
        make_tab_track("bass", "Bass", {28, 33, 38, 43}, c_major,
                       {present_measure(1, c_major,
                                        {note_beat(kQuarter, {tab_note(1, 0, 40, 0)}),
                                         note_beat(kQuarter, {tab_note(1, 3, 43, 0)}),
                                         note_beat(kQuarter, {tab_note(2, 5, 50, 0)}),
                                         note_beat(kQuarter, {tab_note(3, 7, 57, 0)})}),
                        present_measure(2, bb_major, {rest_beat(kWhole)})},
                       2, bb_major);

    assemble::Note vocal_tie = staff_note(60, -2, assemble::NoteKind::kTie);
    assemble::Track vocal = make_staff_track(
        "vocal", "Vocal", common::Instrument::kVocal, 0, c_major,
        {present_measure(1, c_major,
                         {note_beat(kQuarter, {staff_note(60, 0)}),
                          note_beat(kQuarter, {staff_note(64, 0), staff_note(67, 0)}),
                          note_beat(kQuarter, {staff_note(72, 0)}),
                          note_beat(kQuarter, {staff_note(60, 0)})}),
         present_measure(
             2, bb_major,
             {note_beat(kQuarter, {vocal_tie}), rest_beat(), rest_beat(), rest_beat()})},
        2, bb_major);

    assemble::Track trumpet = make_staff_track(
        "trumpet", "Trumpet", common::Instrument::kTrumpet, -2, d_major,
        {present_measure(
             1, d_major,
             {note_beat(kQuarter, {staff_note(64, 2)}), note_beat(kQuarter, {staff_note(68, 2)}),
              note_beat(kQuarter, {staff_note(71, 2)}), note_beat(kQuarter, {staff_note(76, 2)})}),
         present_measure(2, c_major, {rest_beat(kWhole)})},
        2, c_major);

    document.tracks = {std::move(bass), std::move(vocal), std::move(trumpet)};
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

// 7 轨 golden：Bass + V1..V6；通道对跳过打击乐通道 9（用 10..15）。
inline assemble::ScoreDocument multitrack7_document() {
    assemble::ScoreDocument document;
    document.header.title = "MultiSeven";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 120;
    document.measures = {shared_measure(1)};
    const assemble::KeySignature c_major{0, true};
    assemble::Track bass =
        make_tab_track("bass", "Bass", {28, 33, 38, 43}, c_major,
                       {present_measure(1, c_major,
                                        {note_beat(kQuarter, {tab_note(1, 0, 40, 0)}),
                                         note_beat(kQuarter, {tab_note(1, 3, 43, 0)}),
                                         note_beat(kQuarter, {tab_note(2, 5, 50, 0)}),
                                         note_beat(kQuarter, {tab_note(3, 7, 57, 0)})})});
    document.tracks.push_back(std::move(bass));
    for (int index = 0; index < 6; ++index) {
        std::vector<assemble::Beat> beats;
        for (const int pitch : {60, 62, 64, 65}) {
            beats.push_back(note_beat(kQuarter, {staff_note(pitch, 0)}));
        }
        assemble::Track voice =
            make_staff_track("v" + std::to_string(index + 1), "V" + std::to_string(index + 1),
                             common::Instrument::kVocal, 0, c_major,
                             {present_measure(1, c_major, std::move(beats))});
        document.tracks.push_back(std::move(voice));
    }
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

// 非目标 staff-only 单轨 128 音：32 小节 × 4 四分音符 = 写谱/实音 MIDI 0..127（transpose 0）。
inline assemble::ScoreDocument virtual128_document() {
    assemble::ScoreDocument document;
    document.header.title = "VirtualGrid";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 120;
    const assemble::KeySignature c_major{0, true};
    std::vector<assemble::TrackMeasure> bass_measures;
    std::vector<assemble::TrackMeasure> vocal_measures;
    for (int measure = 0; measure < 32; ++measure) {
        document.measures.push_back(shared_measure(measure + 1));
        bass_measures.push_back(present_measure(measure + 1, c_major, {rest_beat(kWhole)}));
        std::vector<assemble::Beat> beats;
        for (int beat = 0; beat < 4; ++beat) {
            beats.push_back(note_beat(kQuarter, {staff_note(measure * 4 + beat, 0)}));
        }
        vocal_measures.push_back(present_measure(measure + 1, c_major, std::move(beats)));
    }
    assemble::Track bass =
        make_tab_track("bass", "Bass", {28, 33, 38, 43}, c_major, std::move(bass_measures));
    assemble::Track vocal = make_staff_track("vocal", "Vocal", common::Instrument::kVocal, 0,
                                             c_major, std::move(vocal_measures));
    document.tracks = {std::move(bass), std::move(vocal)};
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

// 1 小节 4/4：目标 bass（4 个四分音符）+ 调用方追加的其它轨。
inline assemble::ScoreDocument simple_document(int bass_fifths = 0) {
    assemble::ScoreDocument document;
    document.header.title = "KeyTest";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 120;
    document.measures = {shared_measure(1)};
    const assemble::KeySignature key{bass_fifths, true};
    assemble::Track bass =
        make_tab_track("bass", "Bass", {28, 33, 38, 43}, key,
                       {present_measure(1, key,
                                        {note_beat(kQuarter, {tab_note(1, 0, 40, bass_fifths)}),
                                         note_beat(kQuarter, {tab_note(1, 3, 43, bass_fifths)}),
                                         note_beat(kQuarter, {tab_note(2, 5, 50, bass_fifths)}),
                                         note_beat(kQuarter, {tab_note(3, 7, 57, bass_fifths)})})});
    document.tracks = {std::move(bass)};
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

inline std::vector<assemble::Beat> quarter_notes(std::initializer_list<int> written_midis,
                                                 int key = 0) {
    std::vector<assemble::Beat> beats;
    for (const int midi : written_midis) {
        beats.push_back(note_beat(kQuarter, {staff_note(midi, key)}));
    }
    return beats;
}

inline writers::WriteOptions selecting(std::vector<common::TrackId> tracks) {
    writers::WriteOptions options;
    options.tracks = std::move(tracks);
    return options;
}

inline std::string sha256(const std::vector<std::uint8_t>& bytes) {
    return common::sha256_hex(std::span<const std::uint8_t>(bytes));
}

} // namespace aiaomr::test_support::t19d
