// writers MusicXML：静默降级回归（kEmpty/非法 slur/缺 written_pitch/空小节休止时长/strict）
// 与单谱表基础写出（写谱音高、调号、移调、tie/slur、多 voice backup/forward）。
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "io.hpp"
#include "multitrack_fixtures.hpp"
#include "writers.hpp"

using namespace aiaomr::test_support::t19d;
using aiaomr::test_support::has_lossy_code;
using aiaomr::test_support::read_text;
using aiaomr::test_support::ScratchDir;

namespace {

bool has_warning(const std::vector<std::string>& warnings, std::string_view needle) {
    return std::any_of(warnings.begin(), warnings.end(), [needle](const std::string& warning) {
        return warning.find(needle) != std::string::npos;
    });
}

std::size_t count_of(std::string_view text, std::string_view needle) {
    std::size_t count = 0;
    for (std::size_t pos = text.find(needle); pos != std::string_view::npos;
         pos = text.find(needle, pos + needle.size())) {
        ++count;
    }
    return count;
}

// 单小节 staff-only canonical 文档：MusicXML 只写写谱音高，不依赖 TAB 网格。
assemble::ScoreDocument single_measure_document(std::vector<assemble::Beat> beats,
                                                std::vector<assemble::SlurSpan> slurs = {},
                                                int time_beats = 4, int time_beat_type = 4) {
    assemble::ScoreDocument document;
    document.header.title = "MusicXML";
    document.header.artist = "AIAOMR";
    document.measures = {shared_measure(1, time_beats, time_beat_type)};
    const assemble::KeySignature c_major{0, true};
    std::vector<assemble::TrackMeasure> measures;
    measures.push_back(present_measure(1, c_major, std::move(beats), std::move(slurs)));
    assemble::Track track = make_staff_track("lead", "Lead", common::Instrument::kVocal, 0, c_major,
                                             std::move(measures));
    document.tracks = {std::move(track)};
    document.target = assemble::TargetRef{"lead", 0};
    return document;
}

assemble::Beat voice_beat(int voice, int written_midi) {
    assemble::Beat beat = note_beat(kQuarter, {staff_note(written_midi, 0)});
    beat.voice = voice;
    return beat;
}

assemble::Beat piano_beat(int staff_index, int written_midi, int voice = 0) {
    assemble::Beat beat = note_beat(kQuarter, {staff_note(written_midi, 0)});
    beat.notes[0].staff = staff_index;
    beat.voice = voice;
    return beat;
}

std::vector<assemble::Beat> piano_quarters(int staff_index, std::initializer_list<int> midis,
                                           int voice = 0) {
    std::vector<assemble::Beat> beats;
    for (const int midi : midis) {
        beats.push_back(piano_beat(staff_index, midi, voice));
    }
    return beats;
}

assemble::Staff staff_def(int index, skeleton::Clef clef, std::optional<assemble::KeySignature> key,
                          std::vector<skeleton::ClefChange> clef_changes = {},
                          std::vector<assemble::KeyChange> key_changes = {}) {
    assemble::Staff staff;
    staff.index = index;
    staff.clef = clef;
    staff.key = key;
    staff.clef_changes = std::move(clef_changes);
    staff.key_changes = std::move(key_changes);
    return staff;
}

assemble::TrackMeasure piano_measure(int index, std::vector<assemble::StaffMeasure> staves) {
    assemble::TrackMeasure measure;
    measure.measure_index = index;
    measure.present = true;
    measure.staves = std::move(staves);
    return measure;
}

assemble::ScoreDocument piano_document(std::vector<assemble::Measure> shared_measures,
                                       std::vector<assemble::Staff> staves,
                                       std::vector<assemble::TrackMeasure> measures,
                                       int tempo = 120) {
    assemble::ScoreDocument document;
    document.header.title = "Piano";
    document.header.artist = "AIAOMR";
    document.header.tempo = tempo;
    document.measures = std::move(shared_measures);
    assemble::Track track;
    track.header = make_header("piano", "Piano", common::Instrument::kKeys, 0, 0, {}, 24, 0, 0);
    track.staves = std::move(staves);
    track.measures = std::move(measures);
    document.tracks = {std::move(track)};
    document.target = assemble::TargetRef{"piano", 0};
    return document;
}

std::string measure_xml(std::string_view xml, int number) {
    const std::string start = "<measure number=\"" + std::to_string(number) + "\">";
    const std::size_t begin = xml.find(start);
    if (begin == std::string_view::npos) {
        return {};
    }
    const std::size_t end = xml.find("</measure>", begin);
    return std::string(xml.substr(begin, end - begin));
}

} // namespace

TEST_CASE("writers musicxml: 单谱表写谱音高/调号/移调/整小节休止", "[writers][musicxml]") {
    ScratchDir dir("writers_musicxml_basic");
    SECTION("写谱音高/调号/移调直达") {
        const assemble::ScoreDocument document = simple_document();
        const fs::path path = dir / "basic.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK(written.tracks == 1);
        CHECK(written.measures == 1);
        CHECK(written.incomplete_beats == 0);
        CHECK_FALSE(written.lossy);
        CHECK(written.warnings.empty());
        CHECK(written.lossy_reasons.empty());
        const std::string xml = read_text(path);
        CHECK(written.bytes == xml.size());
        CHECK(xml.find("<?xml version=\"1.0\" encoding=\"UTF-8\"?>") != std::string::npos);
        CHECK(xml.find("<part-name>Bass</part-name>") != std::string::npos);
        // simple_document：写谱 E2/G2/D3/A3、C 大调、transpose -12。
        CHECK(xml.find("<pitch><step>E</step><octave>2</octave></pitch>") != std::string::npos);
        CHECK(xml.find("<key><fifths>0</fifths><mode>major</mode></key>") != std::string::npos);
        CHECK(xml.find("<transpose><chromatic>-12</chromatic></transpose>") != std::string::npos);
        CHECK(xml.find("<rest") == std::string::npos);
    }
    SECTION("显式整小节休止写 <rest/> 且 duration 为全音符") {
        const assemble::ScoreDocument document = multi_document();
        const fs::path path = dir / "whole_rest.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        const std::string xml = read_text(path);
        CHECK(xml.find("<note><rest/><duration>3840</duration><voice>1</voice><type>whole</type>"
                       "</note>") != std::string::npos);
    }
}

TEST_CASE("writers musicxml: tie/slur 写出不回归", "[writers][musicxml][tie][slur]") {
    ScratchDir dir("writers_musicxml_tie_slur");
    const assemble::KeySignature c_major{0, true};
    assemble::ScoreDocument document;
    document.measures = {shared_measure(1), shared_measure(2)};
    std::vector<assemble::Beat> first = {
        note_beat(kQuarter, {staff_note(60, 0)}), note_beat(kQuarter, {staff_note(62, 0)}),
        note_beat(kQuarter, {staff_note(64, 0)}), note_beat(kQuarter, {staff_note(65, 0)})};
    std::vector<assemble::Beat> second = {
        note_beat(kQuarter, {staff_note(65, 0, assemble::NoteKind::kTie)}), rest_beat(),
        rest_beat(), rest_beat()};
    std::vector<assemble::SlurSpan> slurs{assemble::SlurSpan{0, 2, assemble::SlurKind::kSlur}};
    std::vector<assemble::TrackMeasure> measures;
    measures.push_back(present_measure(1, c_major, std::move(first), std::move(slurs)));
    measures.push_back(present_measure(2, c_major, std::move(second)));
    assemble::Track track = make_staff_track("lead", "Lead", common::Instrument::kVocal, 0, c_major,
                                             std::move(measures));
    document.tracks = {std::move(track)};
    document.target = assemble::TargetRef{"lead", 0};

    const fs::path path = dir / "tie_slur.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    CHECK_FALSE(result.value().lossy);
    const std::string xml = read_text(path);
    CHECK(xml.find("<slur type=\"start\" number=\"1\"/>") != std::string::npos);
    CHECK(xml.find("<slur type=\"stop\" number=\"1\"/>") != std::string::npos);
    CHECK(xml.find("<tie type=\"start\"/>") != std::string::npos);
    CHECK(xml.find("<tie type=\"stop\"/>") != std::string::npos);
    CHECK(xml.find("<tied type=\"start\"/>") != std::string::npos);
    CHECK(xml.find("<tied type=\"stop\"/>") != std::string::npos);
}

TEST_CASE("writers musicxml: kEmpty 不伪装成休止且标 incomplete_beat",
          "[writers][musicxml][empty]") {
    ScratchDir dir("writers_musicxml_empty_beat");
    assemble::Beat empty;
    empty.duration = kQuarter;
    empty.kind = assemble::BeatKind::kEmpty;
    empty.text = "UNREADABLE: glyph";
    const assemble::ScoreDocument document = single_measure_document(
        {note_beat(kQuarter, {staff_note(60, 0)}), empty, note_beat(kQuarter, {staff_note(62, 0)}),
         note_beat(kQuarter, {staff_note(64, 0)})});

    const fs::path path = dir / "empty_beat.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    const writers::WriteResult& written = result.value();
    CHECK(written.incomplete_beats == 1);
    CHECK(written.lossy);
    CHECK(has_lossy_code(written, "incomplete_beat"));
    CHECK(has_warning(written.warnings, "空占位 beat"));
    const std::string xml = read_text(path);
    // kEmpty 既不写音符也不写 <rest>：forward 推进时值 + words 保留 text 标记。
    CHECK(xml.find("<rest") == std::string::npos);
    CHECK(count_of(xml, "<note>") == 3);
    CHECK(xml.find("<forward><duration>960</duration><voice>1</voice></forward>") !=
          std::string::npos);
    CHECK(xml.find("<words>UNREADABLE: glyph</words>") != std::string::npos);

    const fs::path strict_path = dir / "empty_beat_strict.musicxml";
    const auto strict = writers::write_musicxml(document, strict_path, writers::WriteOptions{true});
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(strict.error().message.find("strict 写出被拒绝") != std::string::npos);
    CHECK(strict.error().message.find("incomplete_beat") != std::string::npos);
    CHECK_FALSE(fs::exists(strict_path));
}

TEST_CASE("writers musicxml: 非法 slur 跳过并标 slur_out_of_range", "[writers][musicxml][slur]") {
    ScratchDir dir("writers_musicxml_invalid_slur");
    std::vector<assemble::SlurSpan> slurs{assemble::SlurSpan{0, 2, assemble::SlurKind::kSlur},
                                          assemble::SlurSpan{-1, 1, assemble::SlurKind::kSlur},
                                          assemble::SlurSpan{2, 1, assemble::SlurKind::kSlur},
                                          assemble::SlurSpan{0, 4, assemble::SlurKind::kSlur}};
    const assemble::ScoreDocument document = single_measure_document(
        {note_beat(kQuarter, {staff_note(60, 0)}), note_beat(kQuarter, {staff_note(62, 0)}),
         note_beat(kQuarter, {staff_note(64, 0)}), note_beat(kQuarter, {staff_note(65, 0)})},
        std::move(slurs));

    const fs::path path = dir / "invalid_slur.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    const writers::WriteResult& written = result.value();
    CHECK(written.lossy);
    CHECK(has_lossy_code(written, "slur_out_of_range"));
    CHECK(has_warning(written.warnings, "slur 范围非法"));
    const std::string xml = read_text(path);
    // 同一小节内合法 slur 仍写出；3 个非法 span 被跳过且不分配 number。
    CHECK(xml.find("<slur type=\"start\" number=\"1\"/>") != std::string::npos);
    CHECK(xml.find("<slur type=\"stop\" number=\"1\"/>") != std::string::npos);
    CHECK(xml.find("number=\"2\"") == std::string::npos);

    const fs::path strict_path = dir / "invalid_slur_strict.musicxml";
    const auto strict = writers::write_musicxml(document, strict_path, writers::WriteOptions{true});
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(strict.error().message.find("slur_out_of_range") != std::string::npos);
    CHECK_FALSE(fs::exists(strict_path));
}

TEST_CASE("writers musicxml: 空小节整小节休止时长按拍号", "[writers][musicxml][empty]") {
    ScratchDir dir("writers_musicxml_empty_measure");
    const assemble::KeySignature c_major{0, true};
    assemble::ScoreDocument document;
    document.measures = {shared_measure(1, 3, 4), shared_measure(2, 7, 8)};
    // 目标 bass 两小节都有内容；被选中的 lead 轨：m1 空小节、m2 缺席（缺席小节写整小节
    // 休止，不记 lossy）。
    std::vector<assemble::TrackMeasure> bass_measures;
    bass_measures.push_back(present_measure(1, c_major, {rest_beat(kHalf), rest_beat(kQuarter)}));
    bass_measures.push_back(
        present_measure(2, c_major, {rest_beat(kHalf), rest_beat(kQuarter), rest_beat(kEighth)}));
    assemble::Track bass =
        make_tab_track("bass", "Bass", {28, 33, 38, 43}, c_major, std::move(bass_measures));
    std::vector<assemble::TrackMeasure> lead_measures;
    lead_measures.push_back(present_measure(1, c_major, {}));
    lead_measures.push_back(absent_measure(2));
    assemble::Track lead = make_staff_track("lead", "Lead", common::Instrument::kVocal, 0, c_major,
                                            std::move(lead_measures));
    document.tracks = {std::move(bass), std::move(lead)};
    document.target = assemble::TargetRef{"bass", 0};

    const writers::WriteOptions options = selecting({"lead"});
    const fs::path path = dir / "empty_measures.musicxml";
    const auto result = writers::write_musicxml(document, path, options);
    REQUIRE(result.ok());
    const writers::WriteResult& written = result.value();
    CHECK(written.tracks == 1);
    CHECK(written.lossy);
    CHECK(has_lossy_code(written, "empty_measure"));
    CHECK(has_warning(written.warnings, "没有 beat（空小节）"));
    const std::string xml = read_text(path);
    CHECK(xml.find("<part-name>Lead</part-name>") != std::string::npos);
    CHECK(xml.find("<time><beats>3</beats><beat-type>4</beat-type></time>") != std::string::npos);
    CHECK(xml.find("<time><beats>7</beats><beat-type>8</beat-type></time>") != std::string::npos);
    CHECK(xml.find("<rest measure=\"yes\"/><duration>2880</duration>") != std::string::npos);
    CHECK(xml.find("<rest measure=\"yes\"/><duration>3360</duration>") != std::string::npos);
    CHECK(xml.find("<duration>3840</duration>") == std::string::npos);

    const fs::path strict_path = dir / "empty_measures_strict.musicxml";
    writers::WriteOptions strict_options = selecting({"lead"});
    strict_options.strict = true;
    const auto strict = writers::write_musicxml(document, strict_path, strict_options);
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(strict.error().message.find("empty_measure") != std::string::npos);
    CHECK_FALSE(fs::exists(strict_path));
}

TEST_CASE("writers musicxml: 缺 written_pitch 返回 E_WRITE 不编造音高",
          "[writers][musicxml][pitch]") {
    ScratchDir dir("writers_musicxml_missing_pitch");
    const assemble::KeySignature c_major{0, true};
    assemble::Note note = tab_note(1, 3, 43, 0);
    note.written_pitch.reset();
    std::vector<assemble::TrackMeasure> measures;
    measures.push_back(
        present_measure(1, c_major, {note_beat(kQuarter, {note}), rest_beat(kHalf), rest_beat()}));
    assemble::Track track =
        make_tab_track("bass", "Bass", {28, 33, 38, 43}, c_major, std::move(measures));
    assemble::ScoreDocument document;
    document.measures = {shared_measure(1)};
    document.tracks = {std::move(track)};
    document.target = assemble::TargetRef{"bass", 0};

    const fs::path path = dir / "missing_pitch.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    CHECK(result.error().message.find("written_pitch") != std::string::npos);
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("writers musicxml: 结构非法 beat 返回 E_WRITE", "[writers][musicxml][error]") {
    ScratchDir dir("writers_musicxml_bad_beat");
    SECTION("normal beat 没有音符") {
        assemble::Beat normal;
        normal.duration = kQuarter;
        normal.kind = assemble::BeatKind::kNormal;
        const assemble::ScoreDocument document =
            single_measure_document({normal, rest_beat(kHalf), rest_beat()});
        const fs::path path = dir / "normal_empty.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("normal beat 没有音符") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("rest beat 带音符") {
        assemble::Beat rest = rest_beat();
        rest.notes.push_back(staff_note(60, 0));
        const assemble::ScoreDocument document =
            single_measure_document({rest, rest_beat(kHalf), rest_beat()});
        const fs::path path = dir / "rest_with_notes.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("rest beat 不应带音符") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("empty beat 带音符") {
        assemble::Beat empty;
        empty.duration = kQuarter;
        empty.kind = assemble::BeatKind::kEmpty;
        empty.notes.push_back(staff_note(60, 0));
        const assemble::ScoreDocument document =
            single_measure_document({empty, rest_beat(kHalf), rest_beat()});
        const fs::path path = dir / "empty_with_notes.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("empty beat 不应带音符") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
}

TEST_CASE("writers musicxml: 多 voice 的 backup/forward 按拍号对齐",
          "[writers][musicxml][voice][timesig]") {
    ScratchDir dir("writers_musicxml_voices");
    SECTION("3/4 双声部：voice1 末尾缺 960 用 forward 补齐") {
        const assemble::ScoreDocument document =
            single_measure_document({voice_beat(0, 60), voice_beat(0, 62), voice_beat(0, 64),
                                     voice_beat(1, 67), voice_beat(1, 69)},
                                    {}, 3, 4);
        const fs::path path = dir / "voices_gap.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK(written.lossy);
        CHECK(has_lossy_code(written, "duration_sum_mismatch"));
        CHECK(has_lossy_code(written, "duration_gap"));
        CHECK(has_warning(written.warnings, "voice 1 时值合计 1920 != 2880"));
        const std::string xml = read_text(path);
        CHECK(xml.find("<backup><duration>2880</duration></backup>") != std::string::npos);
        CHECK(xml.find("<forward><duration>960</duration><voice>2</voice></forward>") !=
              std::string::npos);
        CHECK(xml.find("<backup>") < xml.find("<forward>"));
        CHECK(count_of(xml, "<voice>1</voice>") == 3);
        CHECK(count_of(xml, "<voice>2</voice>") == 3); // 两个 note + 一个 forward
        CHECK(xml.find("<duration>3840</duration>") == std::string::npos);
    }
    SECTION("3/4 双声部都满小节：backup 后无 forward、无 lossy") {
        const assemble::ScoreDocument document =
            single_measure_document({voice_beat(0, 60), voice_beat(0, 62), voice_beat(0, 64),
                                     voice_beat(1, 67), voice_beat(1, 69), voice_beat(1, 71)},
                                    {}, 3, 4);
        const fs::path path = dir / "voices_full.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        const std::string xml = read_text(path);
        CHECK(xml.find("<backup><duration>2880</duration></backup>") != std::string::npos);
        CHECK(xml.find("<forward>") == std::string::npos);
        CHECK(count_of(xml, "<voice>1</voice>") == 3);
        CHECK(count_of(xml, "<voice>2</voice>") == 3);
    }
    SECTION("3/4 单 voice 短小节末尾 forward 补齐") {
        const assemble::ScoreDocument document =
            single_measure_document({voice_beat(0, 60), voice_beat(0, 62)}, {}, 3, 4);
        const fs::path path = dir / "single_gap.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK(result.value().lossy);
        CHECK(has_lossy_code(result.value(), "duration_gap"));
        const std::string xml = read_text(path);
        CHECK(xml.find("<forward><duration>960</duration><voice>1</voice></forward>") !=
              std::string::npos);
    }
}

TEST_CASE("writers musicxml: 双谱表 staves/clef/staff/voice 与 backup 对齐",
          "[writers][musicxml][staff]") {
    ScratchDir dir("writers_musicxml_two_staff");
    SECTION("two_staff_document：staves/clef number/staff 元素/独立 voice") {
        const assemble::ScoreDocument document = two_staff_document();
        const fs::path path = dir / "twostaff.musicxml";
        const auto result = writers::write_musicxml(document, path, selecting({"keys"}));
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK(written.tracks == 1);
        CHECK(written.measures == 2);
        CHECK_FALSE(written.lossy);
        CHECK(written.warnings.empty());
        const std::string xml = read_text(path);
        CHECK(count_of(xml, "<staves>2</staves>") == 1);
        const std::string m1 = measure_xml(xml, 1);
        CHECK(m1.find("<key number=\"1\"><fifths>0</fifths><mode>major</mode></key>") !=
              std::string::npos);
        CHECK(m1.find("<key number=\"2\"><fifths>0</fifths><mode>major</mode></key>") !=
              std::string::npos);
        CHECK(m1.find("<clef number=\"1\"><sign>G</sign><line>2</line></clef>") !=
              std::string::npos);
        CHECK(m1.find("<clef number=\"2\"><sign>F</sign><line>4</line></clef>") !=
              std::string::npos);
        CHECK(count_of(m1, "<staff>1</staff>") == 4); // staff0：2 音符 + 2 休止
        CHECK(count_of(m1, "<staff>2</staff>") == 3); // staff1：1 音符 + 2 休止
        CHECK(count_of(m1, "<voice>1</voice>") == 4);
        CHECK(count_of(m1, "<voice>5</voice>") == 3);
        CHECK(count_of(m1, "<voice>2</voice>") == 0);
        CHECK(m1.find("<backup><duration>3840</duration></backup>") != std::string::npos);
        const std::string m2 = measure_xml(xml, 2);
        CHECK(m2.find("<rest/><duration>3840</duration><voice>1</voice>"
                      "<type>whole</type><staff>1</staff>") != std::string::npos);
        CHECK(m2.find("<rest/><duration>3840</duration><voice>5</voice>"
                      "<type>whole</type><staff>2</staff>") != std::string::npos);
        CHECK(m2.find("<backup><duration>3840</duration></backup>") != std::string::npos);
    }
    SECTION("3/4 双谱表双声部：voice 唯一、各 staff 内 backup/forward 对齐") {
        const assemble::KeySignature c_major{0, true};
        const assemble::KeySignature bb_major{-2, true};
        std::vector<assemble::Beat> upper = piano_quarters(0, {72, 74, 76}, 0);
        std::vector<assemble::Beat> upper_v1 = piano_quarters(0, {60, 62}, 1);
        upper.insert(upper.end(), upper_v1.begin(), upper_v1.end());
        std::vector<assemble::Beat> lower = piano_quarters(1, {48, 50, 52}, 0);
        std::vector<assemble::Beat> lower_v1 = piano_quarters(1, {36, 38}, 1);
        lower.insert(lower.end(), lower_v1.begin(), lower_v1.end());
        const assemble::ScoreDocument document = piano_document(
            {shared_measure(1, 3, 4)},
            {staff_def(0, skeleton::Clef::kTreble, c_major),
             staff_def(1, skeleton::Clef::kBass, bb_major)},
            {piano_measure(1, {staff_measure(skeleton::Clef::kTreble, c_major, std::move(upper)),
                               staff_measure(skeleton::Clef::kBass, bb_major, std::move(lower))})});
        const fs::path path = dir / "two_staff_voices.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK(written.lossy);
        CHECK(has_lossy_code(written, "duration_sum_mismatch"));
        CHECK(has_lossy_code(written, "duration_gap"));
        const std::string xml = read_text(path);
        const std::string m1 = measure_xml(xml, 1);
        CHECK(m1.find("<staves>2</staves>") != std::string::npos);
        CHECK(m1.find("<key number=\"1\"><fifths>0</fifths>") != std::string::npos);
        CHECK(m1.find("<key number=\"2\"><fifths>-2</fifths>") != std::string::npos);
        CHECK(count_of(m1, "<backup>") == 3);
        CHECK(m1.find("<backup><duration>2880</duration></backup>") != std::string::npos);
        CHECK(m1.find("<forward><duration>960</duration><voice>2</voice><staff>1</staff>"
                      "</forward>") != std::string::npos);
        CHECK(m1.find("<forward><duration>960</duration><voice>6</voice><staff>2</staff>"
                      "</forward>") != std::string::npos);
        CHECK(count_of(m1, "<voice>1</voice>") == 3);
        CHECK(count_of(m1, "<voice>2</voice>") == 3); // 2 notes + 1 forward
        CHECK(count_of(m1, "<voice>5</voice>") == 3);
        CHECK(count_of(m1, "<voice>6</voice>") == 3); // 2 notes + 1 forward
        CHECK(m1.find("<voice>2</voice>") < m1.find("<voice>5</voice>"));
    }
    SECTION("双谱表 tie 按 staff+voice 追踪（跨小节不串 staff）") {
        const assemble::KeySignature c_major{0, true};
        assemble::Note upper_tie = staff_note(72, 0, assemble::NoteKind::kTie);
        upper_tie.staff = 0;
        assemble::Note lower_tie = staff_note(48, 0, assemble::NoteKind::kTie);
        lower_tie.staff = 1;
        std::vector<assemble::Beat> upper_m2 = {note_beat(kQuarter, {upper_tie}), rest_beat(kHalf),
                                                rest_beat()};
        std::vector<assemble::Beat> lower_m2 = {note_beat(kQuarter, {lower_tie}), rest_beat(kHalf),
                                                rest_beat()};
        const assemble::ScoreDocument document = piano_document(
            {shared_measure(1), shared_measure(2)},
            {staff_def(0, skeleton::Clef::kTreble, c_major),
             staff_def(1, skeleton::Clef::kBass, c_major)},
            {piano_measure(1, {staff_measure(skeleton::Clef::kTreble, c_major,
                                             piano_quarters(0, {72, 74, 76, 72})),
                               staff_measure(skeleton::Clef::kBass, c_major,
                                             piano_quarters(1, {48, 50, 52, 48}))}),
             piano_measure(2,
                           {staff_measure(skeleton::Clef::kTreble, c_major, std::move(upper_m2)),
                            staff_measure(skeleton::Clef::kBass, c_major, std::move(lower_m2))})});
        const fs::path path = dir / "two_staff_tie.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        const std::string xml = read_text(path);
        CHECK(count_of(measure_xml(xml, 1), "<tie type=\"start\"/>") == 2);
        const std::string m2 = measure_xml(xml, 2);
        CHECK(count_of(m2, "<tie type=\"stop\"/>") == 2);
        CHECK(m2.find("<tie type=\"stop\"/><voice>1</voice><type>quarter</type><staff>1</staff>") !=
              std::string::npos);
        CHECK(m2.find("<tie type=\"stop\"/><voice>5</voice><type>quarter</type><staff>2</staff>") !=
              std::string::npos);
    }
}

TEST_CASE("writers musicxml: 双谱表 kEmpty 与空小节按 staff 写整小节休止",
          "[writers][musicxml][staff][empty]") {
    ScratchDir dir("writers_musicxml_two_staff_empty");
    const assemble::KeySignature c_major{0, true};
    assemble::Beat empty;
    empty.duration = kQuarter;
    empty.kind = assemble::BeatKind::kEmpty;
    empty.text = "UNREADABLE: glyph";
    std::vector<assemble::Beat> upper = {piano_beat(0, 72, 0), empty, piano_beat(0, 74, 0),
                                         piano_beat(0, 76, 0)};
    std::vector<assemble::Beat> lower = piano_quarters(1, {48, 50, 52, 53});
    const assemble::ScoreDocument document = piano_document(
        {shared_measure(1), shared_measure(2), shared_measure(3)},
        {staff_def(0, skeleton::Clef::kTreble, c_major),
         staff_def(1, skeleton::Clef::kBass, c_major)},
        {piano_measure(1, {staff_measure(skeleton::Clef::kTreble, c_major, {}),
                           staff_measure(skeleton::Clef::kBass, c_major, {})}),
         piano_measure(2, {staff_measure(skeleton::Clef::kTreble, c_major, std::move(upper)),
                           staff_measure(skeleton::Clef::kBass, c_major, std::move(lower))}),
         absent_measure(3)});
    const fs::path path = dir / "two_staff_empty.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    const writers::WriteResult& written = result.value();
    CHECK(written.measures == 3);
    CHECK(written.incomplete_beats == 1);
    CHECK(written.lossy);
    CHECK(has_lossy_code(written, "empty_measure"));
    CHECK(has_lossy_code(written, "incomplete_beat"));
    CHECK(has_warning(written.warnings, "没有 beat（空小节）"));
    const std::string xml = read_text(path);
    const std::string m1 = measure_xml(xml, 1);
    CHECK(m1.find("<rest measure=\"yes\"/><duration>3840</duration><voice>1</voice>"
                  "<type>whole</type><staff>1</staff>") != std::string::npos);
    CHECK(m1.find("<rest measure=\"yes\"/><duration>3840</duration><voice>5</voice>"
                  "<type>whole</type><staff>2</staff>") != std::string::npos);
    CHECK(m1.find("<backup><duration>3840</duration></backup>") != std::string::npos);
    const std::string m2 = measure_xml(xml, 2);
    CHECK(m2.find("<rest") == std::string::npos);
    CHECK(count_of(m2, "<note>") == 7); // staff0 3 音符 + staff1 4 音符；kEmpty 只用 forward
    CHECK(m2.find("<words>UNREADABLE: glyph</words>") != std::string::npos);
    CHECK(m2.find("</words></direction-type><staff>1</staff></direction>") != std::string::npos);
    CHECK(m2.find("<forward><duration>960</duration><voice>1</voice><staff>1</staff>"
                  "</forward>") != std::string::npos);
    CHECK(m2.find("<backup><duration>3840</duration></backup>") != std::string::npos);
    // 缺席小节：每个 staff 一个整小节休止 + backup，不计 empty_measure。
    const std::string m3 = measure_xml(xml, 3);
    CHECK(m3.find("<rest measure=\"yes\"/><duration>3840</duration><voice>1</voice>"
                  "<type>whole</type><staff>1</staff>") != std::string::npos);
    CHECK(m3.find("<rest measure=\"yes\"/><duration>3840</duration><voice>5</voice>"
                  "<type>whole</type><staff>2</staff>") != std::string::npos);
    CHECK(m3.find("<backup><duration>3840</duration></backup>") != std::string::npos);
}

TEST_CASE("writers musicxml: repeat/ending/barline 写出", "[writers][musicxml][structure]") {
    ScratchDir dir("writers_musicxml_structure");
    const assemble::KeySignature c_major{0, true};
    SECTION("repeat start/end、ending 1/2、double/final barline") {
        assemble::ScoreDocument document;
        document.header.tempo = 120;
        std::vector<assemble::TrackMeasure> measures;
        for (int index = 1; index <= 5; ++index) {
            assemble::Measure shared = shared_measure(index);
            shared.repeat_open = index == 1;
            shared.repeat_close = index == 2 ? 2 : -1;
            shared.repeat_alternative = index == 2 ? 1 : (index == 3 ? 2 : 0);
            shared.barline = index == 4 ? assemble::BarlineStyle::kDouble
                                        : (index == 5 ? assemble::BarlineStyle::kFinal
                                                      : assemble::BarlineStyle::kSingle);
            document.measures.push_back(shared);
            measures.push_back(present_measure(
                index, c_major,
                quarter_notes({60 + index, 62 + index, 64 + index, 65 + index}, 0)));
        }
        assemble::Track track = make_staff_track("lead", "Lead", common::Instrument::kVocal, 0,
                                                 c_major, std::move(measures));
        document.tracks = {std::move(track)};
        document.target = assemble::TargetRef{"lead", 0};
        const fs::path path = dir / "structure.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        const std::string xml = read_text(path);
        CHECK(measure_xml(xml, 1).find("<barline location=\"left\">"
                                       "<bar-style>heavy-light</bar-style>"
                                       "<repeat direction=\"forward\"/></barline>") !=
              std::string::npos);
        const std::string m2 = measure_xml(xml, 2);
        CHECK(m2.find("<barline location=\"left\"><ending number=\"1\" type=\"start\"/>"
                      "</barline>") != std::string::npos);
        CHECK(m2.find("<barline location=\"right\"><bar-style>light-heavy</bar-style>"
                      "<ending number=\"1\" type=\"stop\"/>"
                      "<repeat direction=\"backward\" times=\"2\"/></barline>") !=
              std::string::npos);
        const std::string m3 = measure_xml(xml, 3);
        CHECK(m3.find("<barline location=\"left\"><ending number=\"2\" type=\"start\"/>"
                      "</barline>") != std::string::npos);
        CHECK(m3.find("<barline location=\"right\"><ending number=\"2\" type=\"stop\"/>"
                      "</barline>") != std::string::npos);
        CHECK(measure_xml(xml, 4).find("<barline location=\"right\">"
                                       "<bar-style>light-light</bar-style></barline>") !=
              std::string::npos);
        CHECK(measure_xml(xml, 5).find("<barline location=\"right\">"
                                       "<bar-style>light-heavy</bar-style></barline>") !=
              std::string::npos);
    }
    SECTION("多小节展开同一 source_index：repeat/ending 边界只写一次") {
        assemble::ScoreDocument document;
        document.header.tempo = 120;
        std::vector<assemble::TrackMeasure> measures;
        for (int index = 1; index <= 2; ++index) {
            assemble::Measure shared = shared_measure(index);
            shared.source_index = 1;       // 同一显示格展开 2 个物理小节
            shared.repeat_alternative = 3; // pass 1+2 -> ending number "1,2"
            shared.repeat_open = index == 1;
            shared.repeat_close = index == 2 ? 2 : -1;
            document.measures.push_back(shared);
            measures.push_back(present_measure(
                index, c_major,
                quarter_notes({60 + index, 62 + index, 64 + index, 65 + index}, 0)));
        }
        assemble::Track track = make_staff_track("lead", "Lead", common::Instrument::kVocal, 0,
                                                 c_major, std::move(measures));
        document.tracks = {std::move(track)};
        document.target = assemble::TargetRef{"lead", 0};
        const fs::path path = dir / "structure_expanded.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        const std::string xml = read_text(path);
        CHECK(count_of(xml, "<repeat direction=\"forward\"/>") == 1);
        CHECK(count_of(xml, "<repeat direction=\"backward\" times=\"2\"/>") == 1);
        CHECK(count_of(xml, "<ending number=\"1,2\" type=\"start\"/>") == 1);
        CHECK(count_of(xml, "<ending number=\"1,2\" type=\"stop\"/>") == 1);
        CHECK(measure_xml(xml, 1).find("<ending number=\"1,2\" type=\"start\"/>") !=
              std::string::npos);
        CHECK(measure_xml(xml, 2).find("<ending number=\"1,2\" type=\"stop\"/>") !=
              std::string::npos);
    }
    SECTION("非法 repeat_close / ending 掩码位记 lossy") {
        assemble::ScoreDocument document = single_measure_document(
            {note_beat(kQuarter, {staff_note(60, 0)}), note_beat(kQuarter, {staff_note(62, 0)}),
             note_beat(kQuarter, {staff_note(64, 0)}), note_beat(kQuarter, {staff_note(65, 0)})});
        document.measures[0].repeat_close = 1;
        document.measures[0].repeat_alternative = 256;
        const fs::path path = dir / "structure_invalid.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK(result.value().lossy);
        CHECK(has_lossy_code(result.value(), "repeat_invalid"));
        CHECK(has_lossy_code(result.value(), "ending_unrepresented"));
        const std::string xml = read_text(path);
        CHECK(xml.find("<repeat") == std::string::npos);
        CHECK(xml.find("<ending") == std::string::npos);
    }
}

TEST_CASE("writers musicxml: navigations 写出并按 source_index 去重",
          "[writers][musicxml][structure][navigation]") {
    ScratchDir dir("writers_musicxml_navigation");
    const assemble::KeySignature c_major{0, true};
    SECTION("六种导航记号写到对应物理小节；展开小节不重复") {
        assemble::ScoreDocument document;
        document.header.tempo = 120;
        std::vector<assemble::TrackMeasure> measures;
        for (int index = 1; index <= 7; ++index) {
            assemble::Measure shared = shared_measure(index);
            shared.source_index = index <= 2 ? index : index - 1; // m2/m3 同一显示格 2
            document.measures.push_back(shared);
            measures.push_back(present_measure(
                index, c_major,
                quarter_notes({60 + index, 62 + index, 64 + index, 65 + index}, 0)));
        }
        document.navigations = {
            {1, skeleton::NavigationKind::kSegno}, {2, skeleton::NavigationKind::kCoda},
            {3, skeleton::NavigationKind::kDc},    {4, skeleton::NavigationKind::kDs},
            {5, skeleton::NavigationKind::kFine},  {6, skeleton::NavigationKind::kToCoda}};
        assemble::Track track = make_staff_track("lead", "Lead", common::Instrument::kVocal, 0,
                                                 c_major, std::move(measures));
        document.tracks = {std::move(track)};
        document.target = assemble::TargetRef{"lead", 0};
        const fs::path path = dir / "navigation.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        const std::string xml = read_text(path);
        const std::string m1 = measure_xml(xml, 1);
        CHECK(m1.find("<direction placement=\"above\"><direction-type><segno/></direction-type>"
                      "<sound segno=\"segno\"/></direction>") != std::string::npos);
        CHECK(m1.find("<segno/>") < m1.find("<note>"));
        const std::string m2 = measure_xml(xml, 2);
        CHECK(m2.find("<coda/>") != std::string::npos);
        CHECK(m2.find("<sound coda=\"coda\"/>") != std::string::npos);
        CHECK(measure_xml(xml, 3).find("<coda/>") == std::string::npos);
        const std::string m4 = measure_xml(xml, 4);
        CHECK(m4.find("<words>D.C.</words>") != std::string::npos);
        CHECK(m4.find("<sound dacapo=\"yes\"/>") != std::string::npos);
        CHECK(m4.find("<words>D.C.</words>") > m4.rfind("</note>"));
        const std::string m5 = measure_xml(xml, 5);
        CHECK(m5.find("<words>D.S.</words>") != std::string::npos);
        CHECK(m5.find("<sound dalsegno=\"segno\"/>") != std::string::npos);
        const std::string m6 = measure_xml(xml, 6);
        CHECK(m6.find("<words>Fine</words>") != std::string::npos);
        CHECK(m6.find("<sound fine=\"yes\"/>") != std::string::npos);
        const std::string m7 = measure_xml(xml, 7);
        CHECK(m7.find("<words>To Coda</words>") != std::string::npos);
        CHECK(m7.find("<sound tocoda=\"coda\"/>") != std::string::npos);
        CHECK(count_of(xml, "<segno/>") == 1);
        CHECK(count_of(xml, "<coda/>") == 1);
    }
    SECTION("导航指向不存在的显示格 -> warning + navigation_out_of_range") {
        assemble::ScoreDocument document = single_measure_document(
            {note_beat(kQuarter, {staff_note(60, 0)}), note_beat(kQuarter, {staff_note(62, 0)}),
             note_beat(kQuarter, {staff_note(64, 0)}), note_beat(kQuarter, {staff_note(65, 0)})});
        document.navigations = {{99, skeleton::NavigationKind::kSegno},
                                {1, skeleton::NavigationKind::kFine}};
        const fs::path path = dir / "navigation_missing.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK(result.value().lossy);
        CHECK(has_lossy_code(result.value(), "navigation_out_of_range"));
        CHECK(has_warning(result.value().warnings, "导航记号找不到对应物理小节"));
        const std::string xml = read_text(path);
        CHECK(count_of(xml, "<segno/>") == 0);
        CHECK(xml.find("<words>Fine</words>") != std::string::npos);
    }
}

TEST_CASE("writers musicxml: tempo direction 仅首小节且 0 不写", "[writers][musicxml][tempo]") {
    ScratchDir dir("writers_musicxml_tempo");
    assemble::ScoreDocument document = simple_document();
    document.measures.push_back(shared_measure(2));
    document.tracks[0].measures.push_back(
        present_measure(2, assemble::KeySignature{0, true}, quarter_notes({40, 43, 50, 57}, 0)));
    document.header.tempo = 96;
    const fs::path path = dir / "tempo.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    CHECK_FALSE(result.value().lossy);
    CHECK(result.value().warnings.empty());
    const std::string xml = read_text(path);
    CHECK(xml.find("<metronome><beat-unit>quarter</beat-unit><per-minute>96</per-minute>"
                   "</metronome>") != std::string::npos);
    CHECK(xml.find("<sound tempo=\"96\"/>") != std::string::npos);
    CHECK(measure_xml(xml, 1).find("<metronome>") != std::string::npos);
    CHECK(measure_xml(xml, 2).find("<metronome>") == std::string::npos);

    SECTION("tempo=0 不写速度且不算 lossy") {
        assemble::ScoreDocument silent = document;
        silent.header.tempo = 0;
        const fs::path silent_path = dir / "tempo_zero.musicxml";
        const auto silent_result = writers::write_musicxml(silent, silent_path);
        REQUIRE(silent_result.ok());
        CHECK_FALSE(silent_result.value().lossy);
        CHECK(has_warning(silent_result.value().warnings, "tempo"));
        const std::string silent_xml = read_text(silent_path);
        CHECK(silent_xml.find("<metronome>") == std::string::npos);
        CHECK(silent_xml.find("<sound tempo=") == std::string::npos);
    }
}

TEST_CASE("writers musicxml: 双谱表逐 staff key/clef 变化", "[writers][musicxml][staff][key]") {
    ScratchDir dir("writers_musicxml_staff_meta");
    const assemble::KeySignature c_major{0, true};
    const assemble::KeySignature bb_major{-2, true};
    const assemble::KeySignature a_major{3, true};
    const assemble::KeySignature eb_major{-3, true};
    const assemble::ScoreDocument document = piano_document(
        {shared_measure(1), shared_measure(2)},
        {staff_def(0, skeleton::Clef::kTreble, c_major, {}, {assemble::KeyChange{2, 3, true}}),
         staff_def(1, skeleton::Clef::kBass, bb_major,
                   {skeleton::ClefChange{2, skeleton::Clef::kTreble}},
                   {assemble::KeyChange{2, -3, true}})},
        {piano_measure(
             1,
             {staff_measure(skeleton::Clef::kTreble, c_major, piano_quarters(0, {72, 74, 76, 77})),
              staff_measure(skeleton::Clef::kBass, bb_major, piano_quarters(1, {48, 50, 52, 53}))}),
         piano_measure(2, {staff_measure(skeleton::Clef::kTreble, a_major,
                                         piano_quarters(0, {72, 74, 76, 77})),
                           staff_measure(skeleton::Clef::kTreble, eb_major,
                                         piano_quarters(1, {48, 50, 52, 53}))})});
    const fs::path path = dir / "staff_meta.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    CHECK_FALSE(result.value().lossy);
    const std::string xml = read_text(path);
    const std::string m1 = measure_xml(xml, 1);
    CHECK(m1.find("<staves>2</staves>") != std::string::npos);
    CHECK(m1.find("<key number=\"1\"><fifths>0</fifths><mode>major</mode></key>") !=
          std::string::npos);
    CHECK(m1.find("<key number=\"2\"><fifths>-2</fifths><mode>major</mode></key>") !=
          std::string::npos);
    CHECK(m1.find("<clef number=\"1\"><sign>G</sign><line>2</line></clef>") != std::string::npos);
    CHECK(m1.find("<clef number=\"2\"><sign>F</sign><line>4</line></clef>") != std::string::npos);
    const std::string m2 = measure_xml(xml, 2);
    CHECK(m2.find("<key number=\"1\"><fifths>3</fifths><mode>major</mode></key>") !=
          std::string::npos);
    CHECK(m2.find("<key number=\"2\"><fifths>-3</fifths><mode>major</mode></key>") !=
          std::string::npos);
    CHECK(m2.find("<clef number=\"1\"><sign>G</sign><line>2</line></clef>") != std::string::npos);
    CHECK(m2.find("<clef number=\"2\"><sign>G</sign><line>2</line></clef>") != std::string::npos);
}

TEST_CASE("writers musicxml: 未知 key/clef 显式 warning/lossy", "[writers][musicxml][staff][key]") {
    ScratchDir dir("writers_musicxml_unknown_meta");
    const assemble::ScoreDocument document =
        piano_document({shared_measure(1)}, {staff_def(0, skeleton::Clef::kUnknown, std::nullopt)},
                       {piano_measure(1, {staff_measure(skeleton::Clef::kUnknown, std::nullopt,
                                                        piano_quarters(0, {60, 62, 64, 65}))})});
    const fs::path path = dir / "unknown_meta.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().lossy);
    CHECK(has_lossy_code(result.value(), "key_unknown"));
    CHECK(has_warning(result.value().warnings, "写谱 key"));
    CHECK(has_warning(result.value().warnings, "谱号未知"));
    const std::string xml = read_text(path);
    CHECK(xml.find("<key>") == std::string::npos);
    CHECK(xml.find("<clef>") == std::string::npos);
}

TEST_CASE("writers musicxml: 闷音/括号音写 notehead，不再静默丢语义",
          "[writers][musicxml][notehead]") {
    ScratchDir dir("writers_musicxml_notehead");
    assemble::Note dead = staff_note(40, 0, assemble::NoteKind::kDead);
    assemble::Note ghost = staff_note(43, 0);
    ghost.ghost = true;
    const assemble::ScoreDocument document =
        single_measure_document({note_beat(kQuarter, {dead}), note_beat(kQuarter, {ghost}),
                                 note_beat(kQuarter, {staff_note(45, 0)}), rest_beat()});

    const fs::path path = dir / "notehead.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    CHECK_FALSE(result.value().lossy);
    const std::string xml = read_text(path);
    CHECK(xml.find("<notehead>x</notehead>") != std::string::npos);
    CHECK(xml.find("<notehead parentheses=\"yes\">normal</notehead>") != std::string::npos);
}

TEST_CASE("writers musicxml: pair 滑音写 start/stop，单侧写单端，未配对记 slide_unmatched",
          "[writers][musicxml][slide]") {
    ScratchDir dir("writers_musicxml_slide");
    const assemble::KeySignature c_major{0, true};
    // staff-only 轨：配对键=写谱 MIDI（与 assemble apply_pair_slides 同口径）。
    const auto slide_document = [&c_major](std::vector<assemble::Beat> first,
                                           std::vector<assemble::Beat> second) {
        assemble::ScoreDocument document;
        document.measures = {shared_measure(1), shared_measure(2)};
        std::vector<assemble::TrackMeasure> measures;
        measures.push_back(present_measure(1, c_major, std::move(first)));
        measures.push_back(present_measure(2, c_major, std::move(second)));
        assemble::Track track = make_staff_track("lead", "Lead", common::Instrument::kVocal, 0,
                                                 c_major, std::move(measures));
        document.tracks = {std::move(track)};
        document.target = assemble::TargetRef{"lead", 0};
        return document;
    };
    const auto with_slide = [](int midi, assemble::SlideKind kind) {
        assemble::Note note = staff_note(midi, 0);
        note.slides = {kind};
        return note;
    };

    SECTION("pair + 单侧都编码成功：只 warning、不记 lossy") {
        const assemble::ScoreDocument document = slide_document(
            {note_beat(kQuarter, {with_slide(60, assemble::SlideKind::kShiftSlideTo)}),
             note_beat(kQuarter, {staff_note(60, 0)}),
             note_beat(kQuarter, {with_slide(62, assemble::SlideKind::kLegatoSlideTo)}),
             note_beat(kQuarter, {staff_note(62, 0)})},
            {note_beat(kQuarter, {with_slide(64, assemble::SlideKind::kOutUpwards)}),
             note_beat(kQuarter, {with_slide(65, assemble::SlideKind::kIntoFromBelow)}),
             rest_beat(), rest_beat()});
        const fs::path path = dir / "slide.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK_FALSE(written.lossy);
        CHECK(has_warning(written.warnings, "legato/shift"));
        CHECK(has_warning(written.warnings, "单侧滑音方向"));
        const std::string xml = read_text(path);
        // 两条 pair：起点 start、终点 stop，number 成对。
        CHECK(count_of(xml, "<slide type=\"start\" line-type=\"solid\" number=\"") == 3);
        CHECK(xml.find("<slide type=\"start\" line-type=\"solid\" number=\"1\"/>") !=
              std::string::npos);
        CHECK(xml.find("<slide type=\"stop\" number=\"1\"/>") != std::string::npos);
        CHECK(xml.find("<slide type=\"start\" line-type=\"solid\" number=\"2\"/>") !=
              std::string::npos);
        CHECK(xml.find("<slide type=\"stop\" number=\"2\"/>") != std::string::npos);
        // 单侧 out 只有 start、单侧 in 只有 stop。
        CHECK(xml.find("<slide type=\"start\" line-type=\"solid\" number=\"3\"/>") !=
              std::string::npos);
        CHECK(xml.find("<slide type=\"stop\" number=\"4\"/>") != std::string::npos);
        CHECK(xml.find("<slide type=\"stop\" number=\"3\"/>") == std::string::npos);
        CHECK(xml.find("<slide type=\"start\" line-type=\"solid\" number=\"4\"/>") ==
              std::string::npos);
    }

    SECTION("pair 被休止打断：slide_unmatched lossy，strict 拒绝且不落盘") {
        const assemble::ScoreDocument document = slide_document(
            {note_beat(kQuarter, {with_slide(60, assemble::SlideKind::kShiftSlideTo)}), rest_beat(),
             note_beat(kQuarter, {staff_note(60, 0)}), rest_beat()},
            {rest_beat(), rest_beat(), rest_beat(), rest_beat()});
        const fs::path path = dir / "slide_unmatched.musicxml";
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK(result.value().lossy);
        CHECK(has_lossy_code(result.value(), "slide_unmatched"));
        const std::string xml = read_text(path);
        CHECK(xml.find("<slide") == std::string::npos);

        const fs::path strict_path = dir / "slide_unmatched_strict.musicxml";
        const auto strict =
            writers::write_musicxml(document, strict_path, writers::WriteOptions{true});
        REQUIRE_FALSE(strict.ok());
        CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
        CHECK_FALSE(fs::exists(strict_path));
    }
}

TEST_CASE("writers musicxml: 原子落盘——写失败保留既有目标，成功时覆盖",
          "[writers][musicxml][atomic]") {
    ScratchDir dir("writers_musicxml_atomic");
    const assemble::ScoreDocument document = simple_document();
    const fs::path path = dir / "atomic.musicxml";
    const fs::path temporary = fs::path(path.string() + ".tmp");

    SECTION("临时文件路径被目录占住：写失败、既有目标保持原样") {
        REQUIRE(aiaomr::test_support::write_text(path, "ORIGINAL"));
        REQUIRE(fs::create_directories(temporary));
        const auto result = writers::write_musicxml(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(read_text(path) == "ORIGINAL");
    }
    SECTION("成功时覆盖既有目标并清掉临时文件") {
        REQUIRE(aiaomr::test_support::write_text(path, "ORIGINAL"));
        const auto result = writers::write_musicxml(document, path);
        REQUIRE(result.ok());
        CHECK(read_text(path).find("<score-partwise") != std::string::npos);
        CHECK_FALSE(fs::exists(temporary));
    }
}
