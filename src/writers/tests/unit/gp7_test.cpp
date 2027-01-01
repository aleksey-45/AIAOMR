// writers GP7：slur -> Beat 级 <Legato origin/destination> 链。起点 T/F、中间 T/T、终点 F/T；
// 按端点 voice 过滤中间拍（夹着其他 voice 的拍跳过）；相邻 slur 共享端点按 OR 合并成连续链
// （不算重叠）；部分重叠 [0,3]+[2,5] OR 合并并记 slur_overlap_merged；不相邻 slur 边界分离；
// 无 slur 不写 Legato；端点 voice 不同 -> lossy slur_unrepresented（strict 拒绝）。所有
// SlurKind 都按乐句 Legato 写，不写 <Slur> 节点、不写 hammer/pull 的 Hopo*。
// 另覆盖双谱表写谱 key 冲突：MasterBar Key 取首个 known key，其余记 key_conflict lossy（strict
// 拒绝）。
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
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
    for (const std::string& warning : warnings) {
        if (warning.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::size_t count_of(std::string_view text, std::string_view needle) {
    std::size_t count = 0;
    for (std::size_t pos = text.find(needle); pos != std::string_view::npos;
         pos = text.find(needle, pos + needle.size())) {
        ++count;
    }
    return count;
}

// 单小节 staff-only canonical 文档（4/4、C 大调、target=lead）；slur 的 from/to 是 beats 下标。
assemble::ScoreDocument slur_document(std::vector<assemble::Beat> beats,
                                      std::vector<assemble::SlurSpan> slurs) {
    const assemble::KeySignature c_major{0, true};
    assemble::ScoreDocument document;
    document.header.title = "GP7 slur";
    document.header.artist = "AIAOMR";
    document.measures = {shared_measure(1)};
    std::vector<assemble::TrackMeasure> measures;
    measures.push_back(present_measure(1, c_major, std::move(beats), std::move(slurs)));
    document.tracks = {make_staff_track("lead", "Lead", common::Instrument::kVocal, 0, c_major,
                                        std::move(measures))};
    document.target = assemble::TargetRef{"lead", 0};
    return document;
}

std::vector<assemble::Beat> four_quarters() {
    return {note_beat(kQuarter, {staff_note(60)}), note_beat(kQuarter, {staff_note(62)}),
            note_beat(kQuarter, {staff_note(64)}), note_beat(kQuarter, {staff_note(65)})};
}

assemble::Beat voice_quarter(int voice, int written_midi) {
    assemble::Beat beat = note_beat(kQuarter, {staff_note(written_midi)});
    beat.voice = voice;
    return beat;
}

// 1 track 2 staves 的单小节文档（kKeys；上谱表 treble、下谱表 bass），两 staff 各给一个 key。
assemble::ScoreDocument two_staff_key_document(assemble::KeySignature upper_key,
                                               assemble::KeySignature lower_key) {
    assemble::ScoreDocument document;
    document.header.title = "GP7 key";
    document.header.artist = "AIAOMR";
    document.header.tempo = 120;
    document.measures = {shared_measure(1)};
    assemble::Track piano;
    piano.header =
        make_header("piano", "Piano", common::Instrument::kKeys, 0, 0, {}, 24, 0, std::nullopt);
    assemble::Staff upper;
    upper.index = 0;
    upper.clef = skeleton::Clef::kTreble;
    upper.key = upper_key;
    assemble::Staff lower;
    lower.index = 1;
    lower.clef = kBassClef;
    lower.key = lower_key;
    piano.staves = {upper, lower};
    assemble::TrackMeasure measure;
    measure.measure_index = 1;
    measure.present = true;
    measure.staves.push_back(
        staff_measure(skeleton::Clef::kTreble, upper_key,
                      {note_beat(kHalf, {staff_note(72)}), note_beat(kHalf, {staff_note(76)})}));
    assemble::Note low = staff_note(48);
    low.staff = 1;
    assemble::Note low2 = staff_note(55);
    low2.staff = 1;
    measure.staves.push_back(
        staff_measure(kBassClef, lower_key, {note_beat(kHalf, {low}), note_beat(kHalf, {low2})}));
    piano.measures = {std::move(measure)};
    document.tracks = {std::move(piano)};
    document.target = assemble::TargetRef{"piano", 0};
    return document;
}

std::string legato_attr(bool origin, bool destination) {
    return "<Legato origin=\"" + std::string(origin ? "true" : "false") + "\" destination=\"" +
           std::string(destination ? "true" : "false") + "\" />";
}

// .gp 是 ZIP store（无压缩）：Content/score.gpif 原文连续嵌在字节里，直接按字符串切 Beat 块。
std::string beat_block(std::string_view zip, int beat_id) {
    const std::string open = "<Beat id=\"" + std::to_string(beat_id) + "\">";
    const std::size_t begin = zip.find(open);
    if (begin == std::string_view::npos) {
        return {};
    }
    const std::size_t end = zip.find("</Beat>", begin);
    if (end == std::string_view::npos) {
        return {};
    }
    return std::string(zip.substr(begin, end - begin));
}

} // namespace

TEST_CASE("writers gp7: slur 写 Beat 级 Legato 链（起点/中间/终点）", "[writers][gp7][slur]") {
    ScratchDir dir("writers_gp7_slur_chain");
    const assemble::ScoreDocument document =
        slur_document(four_quarters(), {assemble::SlurSpan{0, 3, assemble::SlurKind::kSlur}});
    const fs::path path = dir / "slur_chain.gp";
    const auto result = writers::write_gp7(document, path);
    REQUIRE(result.ok());
    const writers::WriteResult& written = result.value();
    CHECK_FALSE(written.lossy);
    CHECK(written.lossy_reasons.empty());
    CHECK_FALSE(has_lossy_code(written, "slur_unrepresented"));
    const std::string zip = read_text(path);
    CHECK(count_of(zip, "<Legato ") == 4);
    CHECK(beat_block(zip, 0).find(legato_attr(true, false)) != std::string::npos);
    CHECK(beat_block(zip, 1).find(legato_attr(true, true)) != std::string::npos);
    CHECK(beat_block(zip, 2).find(legato_attr(true, true)) != std::string::npos);
    CHECK(beat_block(zip, 3).find(legato_attr(false, true)) != std::string::npos);
    // Legato 与 Dynamic/Rhythm 同级，位于 Rhythm 之前（与真实 GPIF / alphaTab GpifWriter 一致）。
    const std::string first = beat_block(zip, 0);
    CHECK(first.find("<Dynamic>MF</Dynamic>") != std::string::npos);
    CHECK(first.find(legato_attr(true, false)) < first.find("<Rhythm "));
    // 不写 <Slur> 节点；不写 hammer/pull 的 Hopo*。
    CHECK(zip.find("<Slur") == std::string::npos);
    CHECK(zip.find("Hopo") == std::string::npos);
}

TEST_CASE("writers gp7: 相邻 slur 合并为连续 Legato 链、不相邻 slur 边界分离",
          "[writers][gp7][slur]") {
    ScratchDir dir("writers_gp7_slur_merge");
    // 5 个 beat：quarter x3 + eighth x2 = 4/4。
    const std::vector<assemble::Beat> beats = {
        note_beat(kQuarter, {staff_note(60)}), note_beat(kQuarter, {staff_note(62)}),
        note_beat(kQuarter, {staff_note(64)}), note_beat(kEighth, {staff_note(65)}),
        note_beat(kEighth, {staff_note(67)})};
    SECTION("相邻 slur [0,2]+[2,4]：共享端点按 OR 合并成 0..4 连续链") {
        const assemble::ScoreDocument document =
            slur_document(beats, {assemble::SlurSpan{0, 2, assemble::SlurKind::kSlur},
                                  assemble::SlurSpan{2, 4, assemble::SlurKind::kPullOff}});
        const fs::path path = dir / "adjacent.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        CHECK_FALSE(has_lossy_code(result.value(), "slur_overlap_merged"));
        const std::string zip = read_text(path);
        CHECK(count_of(zip, "<Legato ") == 5);
        CHECK(beat_block(zip, 0).find(legato_attr(true, false)) != std::string::npos);
        CHECK(beat_block(zip, 1).find(legato_attr(true, true)) != std::string::npos);
        CHECK(beat_block(zip, 2).find(legato_attr(true, true)) != std::string::npos);
        CHECK(beat_block(zip, 3).find(legato_attr(true, true)) != std::string::npos);
        CHECK(beat_block(zip, 4).find(legato_attr(false, true)) != std::string::npos);
        CHECK(zip.find("Hopo") == std::string::npos);
    }
    SECTION("不相邻 slur [0,1]+[3,4]：beat2 无 Legato，两条独立链") {
        const assemble::ScoreDocument document =
            slur_document(beats, {assemble::SlurSpan{0, 1, assemble::SlurKind::kHammerOn},
                                  assemble::SlurSpan{3, 4, assemble::SlurKind::kPullOff}});
        const fs::path path = dir / "disjoint.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        const std::string zip = read_text(path);
        CHECK(count_of(zip, "<Legato ") == 4);
        CHECK(beat_block(zip, 0).find(legato_attr(true, false)) != std::string::npos);
        CHECK(beat_block(zip, 1).find(legato_attr(false, true)) != std::string::npos);
        CHECK(beat_block(zip, 2).find("<Legato ") == std::string::npos);
        CHECK(beat_block(zip, 3).find(legato_attr(true, false)) != std::string::npos);
        CHECK(beat_block(zip, 4).find(legato_attr(false, true)) != std::string::npos);
        CHECK(zip.find("Hopo") == std::string::npos);
    }
}

TEST_CASE("writers gp7: 无 slur 不写 Legato 元素", "[writers][gp7][slur]") {
    ScratchDir dir("writers_gp7_no_slur");
    const assemble::ScoreDocument document = slur_document(four_quarters(), {});
    const fs::path path = dir / "no_slur.gp";
    const auto result = writers::write_gp7(document, path);
    REQUIRE(result.ok());
    CHECK_FALSE(result.value().lossy);
    const std::string zip = read_text(path);
    CHECK(zip.find("<Legato ") == std::string::npos);
    CHECK(zip.find("Hopo") == std::string::npos);
}

TEST_CASE("writers gp7: 多声部 slur 按端点 voice 过滤中间拍；端点 voice 不同才 lossy",
          "[writers][gp7][slur][lossy]") {
    ScratchDir dir("writers_gp7_slur_voices");
    SECTION("交错双 voice：同 voice 端点、中间夹另一 voice 拍 -> 只标端点 voice 的拍，不 lossy") {
        // 8 个交错拍：偶数下标 v0、奇数下标 v1；各 voice 4 个四分音符 = 4/4。
        std::vector<assemble::Beat> beats;
        for (int index = 0; index < 4; ++index) {
            beats.push_back(voice_quarter(0, 60 + index));
            beats.push_back(voice_quarter(1, 48 + index));
        }
        // GPIF Beat id 按 voice 分组编：v0 的源拍 0/2/4 -> Beat id 0/1/2；v1 的 4 拍 -> id 4..7。
        // [0,4]：v0 的源拍 0/2/4 -> id0 T/F、id1 T/T、id2 F/T；v1 拍与 v0 第 4 拍(id3) 无 Legato。
        const assemble::ScoreDocument document = slur_document(
            std::move(beats), {assemble::SlurSpan{0, 4, assemble::SlurKind::kPullOff}});
        const fs::path path = dir / "interleaved.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK_FALSE(written.lossy);
        CHECK(written.lossy_reasons.empty());
        const std::string zip = read_text(path);
        CHECK(count_of(zip, "<Legato ") == 3);
        CHECK(beat_block(zip, 0).find(legato_attr(true, false)) != std::string::npos);
        CHECK(beat_block(zip, 1).find(legato_attr(true, true)) != std::string::npos);
        CHECK(beat_block(zip, 2).find(legato_attr(false, true)) != std::string::npos);
        for (int beat_id = 3; beat_id < 8; ++beat_id) {
            CHECK(beat_block(zip, beat_id).find("<Legato ") == std::string::npos);
        }
    }
    SECTION("端点 voice 不同 -> 不写 Legato、lossy slur_unrepresented、strict 拒绝") {
        // 8 拍 voice 序列 0,0,1,1,0,0,1,1；各 voice 4 个四分音符。slur [1,2] 端点 v0 -> v1。
        std::vector<assemble::Beat> beats;
        for (int index = 0; index < 8; ++index) {
            beats.push_back(voice_quarter((index % 4) < 2 ? 0 : 1, 60 + index));
        }
        const assemble::ScoreDocument document =
            slur_document(std::move(beats), {assemble::SlurSpan{1, 2, assemble::SlurKind::kSlur}});
        const fs::path path = dir / "endpoint_voice.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK(written.lossy);
        CHECK(has_lossy_code(written, "slur_unrepresented"));
        CHECK(has_warning(written.warnings, "端点 voice"));
        CHECK(read_text(path).find("<Legato ") == std::string::npos);
        // strict 拒绝端点 voice 不同的 slur 且不落盘。
        const fs::path strict_path = dir / "endpoint_voice_strict.gp";
        const auto strict = writers::write_gp7(document, strict_path, writers::WriteOptions{true});
        REQUIRE_FALSE(strict.ok());
        CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
        CHECK_FALSE(fs::exists(strict_path));
    }
    SECTION("多声部小节内同 voice 的连续拍：仍写 Legato") {
        std::vector<assemble::Beat> grouped;
        for (int index = 0; index < 4; ++index) {
            grouped.push_back(voice_quarter(0, 60 + index));
        }
        for (int index = 0; index < 4; ++index) {
            grouped.push_back(voice_quarter(1, 48 + index));
        }
        const assemble::ScoreDocument document = slur_document(
            std::move(grouped), {assemble::SlurSpan{0, 2, assemble::SlurKind::kSlur}});
        const fs::path path = dir / "grouped_voice.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        const std::string zip = read_text(path);
        CHECK(count_of(zip, "<Legato ") == 3);
        CHECK(beat_block(zip, 0).find(legato_attr(true, false)) != std::string::npos);
        CHECK(beat_block(zip, 1).find(legato_attr(true, true)) != std::string::npos);
        CHECK(beat_block(zip, 2).find(legato_attr(false, true)) != std::string::npos);
        CHECK(beat_block(zip, 3).find("<Legato ") == std::string::npos);
    }
}

TEST_CASE("writers gp7: 重叠 slur 按 OR 合并并记 slur_overlap_merged",
          "[writers][gp7][slur][lossy]") {
    ScratchDir dir("writers_gp7_slur_overlap");
    // 6 个 beat：2 个四分 + 4 个八分 = 4/4（2 + 4*0.5 = 4）。
    const std::vector<assemble::Beat> beats = {
        note_beat(kQuarter, {staff_note(60)}), note_beat(kQuarter, {staff_note(62)}),
        note_beat(kEighth, {staff_note(64)}),  note_beat(kEighth, {staff_note(65)}),
        note_beat(kEighth, {staff_note(67)}),  note_beat(kEighth, {staff_note(69)})};
    // 重叠 [0,3]+[2,5]：beat2/3 被两条链覆盖 -> OR 合并成 0..5 一条连续链，记 lossy。
    const assemble::ScoreDocument document =
        slur_document(beats, {assemble::SlurSpan{0, 3, assemble::SlurKind::kSlur},
                              assemble::SlurSpan{2, 5, assemble::SlurKind::kPullOff}});
    const fs::path path = dir / "overlap.gp";
    const auto result = writers::write_gp7(document, path);
    REQUIRE(result.ok());
    const writers::WriteResult& written = result.value();
    CHECK(written.lossy);
    CHECK(has_lossy_code(written, "slur_overlap_merged"));
    CHECK_FALSE(has_lossy_code(written, "slur_unrepresented"));
    CHECK(has_warning(written.warnings, "重叠"));
    const std::string zip = read_text(path);
    CHECK(count_of(zip, "<Legato ") == 6);
    CHECK(beat_block(zip, 0).find(legato_attr(true, false)) != std::string::npos);
    CHECK(beat_block(zip, 1).find(legato_attr(true, true)) != std::string::npos);
    CHECK(beat_block(zip, 2).find(legato_attr(true, true)) != std::string::npos);
    CHECK(beat_block(zip, 3).find(legato_attr(true, true)) != std::string::npos);
    CHECK(beat_block(zip, 4).find(legato_attr(true, true)) != std::string::npos);
    CHECK(beat_block(zip, 5).find(legato_attr(false, true)) != std::string::npos);
    // strict 拒绝合并 lossy 且不落盘。
    const fs::path strict_path = dir / "overlap_strict.gp";
    const auto strict = writers::write_gp7(document, strict_path, writers::WriteOptions{true});
    REQUIRE_FALSE(strict.ok());
    CHECK_FALSE(fs::exists(strict_path));
}

TEST_CASE("writers gp7: 双谱表写谱 key 冲突降级为 key_conflict lossy（MasterBar 取首个 key）",
          "[writers][gp7][key][lossy]") {
    ScratchDir dir("writers_gp7_key_conflict");
    const assemble::KeySignature a_major{3, true};
    const assemble::KeySignature b_flat_major{-2, true};
    SECTION("2 staves 不同 key：写出成功、lossy key_conflict、MasterBar 取第一个 known key") {
        const assemble::ScoreDocument document = two_staff_key_document(a_major, b_flat_major);
        const fs::path path = dir / "conflict.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK(written.lossy);
        CHECK(has_lossy_code(written, "key_conflict"));
        CHECK_FALSE(has_lossy_code(written, "key_unknown"));
        CHECK(has_warning(written.warnings, "写谱 key 冲突"));
        CHECK(has_warning(written.warnings, "小节 1"));
        const std::string zip = read_text(path);
        CHECK(zip.find("<AccidentalCount>3</AccidentalCount>\n<Mode>Major</Mode>") !=
              std::string::npos);
        CHECK(zip.find("<AccidentalCount>-2</AccidentalCount>") == std::string::npos);
        // strict 拒绝 key_conflict 且不落盘。
        const fs::path strict_path = dir / "conflict_strict.gp";
        const auto strict = writers::write_gp7(document, strict_path, writers::WriteOptions{true});
        REQUIRE_FALSE(strict.ok());
        CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
        CHECK_FALSE(fs::exists(strict_path));
    }
    SECTION("2 staves 相同 key：无 key_conflict、lossy=false") {
        const assemble::ScoreDocument document = two_staff_key_document(a_major, a_major);
        const fs::path path = dir / "same_key.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        CHECK_FALSE(result.value().lossy);
        CHECK_FALSE(has_lossy_code(result.value(), "key_conflict"));
        CHECK(read_text(path).find("<AccidentalCount>3</AccidentalCount>") != std::string::npos);
    }
    SECTION("同 fifths 但 major 不同也算冲突：MasterBar Mode 取第一个 known key") {
        const assemble::ScoreDocument document = two_staff_key_document(
            assemble::KeySignature{0, true}, assemble::KeySignature{0, false});
        const fs::path path = dir / "major_conflict.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        const writers::WriteResult& written = result.value();
        CHECK(written.lossy);
        CHECK(has_lossy_code(written, "key_conflict"));
        const std::string zip = read_text(path);
        CHECK(zip.find("<AccidentalCount>0</AccidentalCount>\n<Mode>Major</Mode>") !=
              std::string::npos);
        CHECK(zip.find("<Mode>Minor</Mode>") == std::string::npos);
    }
    SECTION("fifths 超 -7..7 仍是 E_WRITE 且不落盘") {
        const assemble::ScoreDocument document = two_staff_key_document(
            assemble::KeySignature{8, true}, assemble::KeySignature{8, true});
        const fs::path path = dir / "invalid_fifths.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("fifths") != std::string::npos);
        CHECK(result.error().message.find("越界") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
}

TEST_CASE("writers gp7: 写谱/实音八度越界（0..9）返回 E_WRITE", "[writers][gp7][pitch]") {
    ScratchDir dir("writers_gp7_octave");
    const assemble::KeySignature c_major{0, true};
    assemble::Note note = staff_note(60, 0);
    // B#-1：common::pitch_valid 只管 midi 0..127（通过），但 GPIF octave 限 0..9。
    note.written_pitch = common::pitch_from_midi(12, 7);
    REQUIRE(note.written_pitch.has_value());
    REQUIRE(note.written_pitch->octave == -1);
    std::vector<assemble::TrackMeasure> measures;
    measures.push_back(
        present_measure(1, c_major, {note_beat(kQuarter, {note}), rest_beat(kHalf), rest_beat()}));
    assemble::ScoreDocument document;
    document.header.title = "GP7 octave";
    document.header.tempo = 120;
    document.measures = {shared_measure(1)};
    document.tracks = {make_staff_track("lead", "Lead", common::Instrument::kVocal, 0, c_major,
                                        std::move(measures))};
    document.target = assemble::TargetRef{"lead", 0};

    const fs::path path = dir / "octave.gp";
    const auto result = writers::write_gp7(document, path);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    CHECK(result.error().message.find("八度") != std::string::npos);
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("writers gp7: 默认写出整条目标轨时，非目标 staff 的空拍计入 incomplete/lossy",
          "[writers][gp7][two-staff][lossy]") {
    ScratchDir dir("writers_gp7_two_staff_target");
    const assemble::KeySignature c_major{0, true};
    assemble::ScoreDocument document;
    document.header.title = "GP7 two staff target";
    document.header.tempo = 120;
    document.measures = {shared_measure(1)};
    assemble::Track piano;
    piano.header =
        make_header("piano", "Piano", common::Instrument::kKeys, 0, 0, {}, 24, 0, std::nullopt);
    assemble::Staff upper;
    upper.index = 0;
    upper.clef = skeleton::Clef::kTreble;
    upper.key = c_major;
    assemble::Staff lower;
    lower.index = 1;
    lower.clef = kBassClef;
    lower.key = c_major;
    piano.staves = {upper, lower};
    assemble::TrackMeasure measure;
    measure.measure_index = 1;
    measure.present = true;
    measure.staves.push_back(
        staff_measure(skeleton::Clef::kTreble, c_major,
                      {note_beat(kHalf, {staff_note(72)}), note_beat(kHalf, {staff_note(76)})}));
    assemble::Note low = staff_note(48);
    low.staff = 1;
    assemble::Beat empty;
    empty.duration = kQuarter;
    empty.kind = assemble::BeatKind::kEmpty;
    empty.text = "UNREADABLE";
    measure.staves.push_back(
        staff_measure(kBassClef, c_major, {note_beat(kQuarter, {low}), empty, rest_beat(kHalf)}));
    piano.measures = {std::move(measure)};
    document.tracks = {std::move(piano)};
    document.target = assemble::TargetRef{"piano", 0};

    // 默认（不传 tracks）写出整条目标轨：第二 staff 的空拍必须进入 incomplete_beats 与 lossy。
    const fs::path path = dir / "two_staff_target.gp";
    const auto result = writers::write_gp7(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().incomplete_beats == 1);
    CHECK(has_lossy_code(result.value(), "incomplete_beat"));

    // strict 必须拒绝且不落盘。
    const fs::path strict_path = dir / "two_staff_target_strict.gp";
    const auto strict = writers::write_gp7(document, strict_path, writers::WriteOptions{true});
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK_FALSE(fs::exists(strict_path));
}

TEST_CASE("writers gp7: system_break_after 写为每 system 小节数布局（score/track 一致）",
          "[writers][gp7][layout]") {
    ScratchDir dir("writers_gp7_system_layout");
    const assemble::KeySignature c_major{0, true};
    const auto layout_document = [&c_major](std::vector<int> source_indices) {
        assemble::ScoreDocument document;
        document.header.title = "GP7 systems";
        document.header.artist = "AIAOMR";
        document.header.tempo = 120;
        std::vector<assemble::TrackMeasure> measures;
        for (std::size_t index = 0; index < source_indices.size(); ++index) {
            assemble::Measure measure = shared_measure(static_cast<int>(index) + 1);
            measure.source_index = source_indices[index];
            document.measures.push_back(measure);
            measures.push_back(
                present_measure(static_cast<int>(index) + 1, c_major, four_quarters()));
        }
        document.tracks = {make_staff_track("lead", "Lead", common::Instrument::kVocal, 0, c_major,
                                            std::move(measures))};
        document.target = assemble::TargetRef{"lead", 0};
        return document;
    };

    SECTION("5 小节 breaks={3}：每 system 小节数 3+2，score 与 track 级一致") {
        assemble::ScoreDocument document = layout_document({1, 2, 3, 4, 5});
        document.system_break_after = {3};
        const fs::path path = dir / "systems.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        const std::string zip = read_text(path);
        CHECK(zip.find("<ScoreSystemsLayout>3 2</ScoreSystemsLayout>") != std::string::npos);
        CHECK(zip.find("<SystemsLayout>3 2</SystemsLayout>") != std::string::npos);
        CHECK(zip.find("<ScoreSystemsDefaultLayout>4</ScoreSystemsDefaultLayout>") !=
              std::string::npos);
        CHECK(zip.find("<SystemsDefautLayout>4</SystemsDefautLayout>") != std::string::npos);
    }

    SECTION("多小节休止展开：断行落在显示格末物理小节之后（4+1）") {
        assemble::ScoreDocument document = layout_document({1, 2, 2, 3, 4});
        document.system_break_after = {3};
        const fs::path path = dir / "multirest.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        const std::string zip = read_text(path);
        CHECK(zip.find("<ScoreSystemsLayout>4 1</ScoreSystemsLayout>") != std::string::npos);
        CHECK(zip.find("<SystemsLayout>4 1</SystemsLayout>") != std::string::npos);
    }

    SECTION("无显式边界：保留旧的固定布局 4") {
        const assemble::ScoreDocument document = layout_document({1, 2, 3, 4, 5});
        const fs::path path = dir / "default.gp";
        const auto result = writers::write_gp7(document, path);
        REQUIRE(result.ok());
        const std::string zip = read_text(path);
        CHECK(zip.find("<ScoreSystemsLayout>4</ScoreSystemsLayout>") != std::string::npos);
        CHECK(zip.find("<SystemsLayout>4</SystemsLayout>") != std::string::npos);
    }
}
