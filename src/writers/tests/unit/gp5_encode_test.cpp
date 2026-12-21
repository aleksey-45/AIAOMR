// writers：GP5 子集编码的最小闭环。字节布局见 docs/spec/gp5_format_notes.md；
// 真正“写得对不对”由 Python oracle（PyGuitarPro parse）在集成测试里判，这里只守
// 结构、确定性和错误路径。
#include <algorithm>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "io.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace assemble = aiaomr::assemble;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

using aiaomr::test_support::has_lossy_code;
using aiaomr::test_support::read_bytes;

namespace {

assemble::ScoreDocument minimal_document() {
    assemble::ScoreDocument document;
    document.header.title = "Test";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};  // 低音弦在前：E1 A1 D2 G2
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;

    assemble::Measure first;
    first.index = 1;
    first.time_beats = 4;
    first.time_beat_type = 4;
    assemble::Beat note;
    note.duration = assemble::DurationValue::kQuarter;
    note.notes.push_back(assemble::Note{1, 3, assemble::NoteKind::kNormal, false, {}});
    first.beats.push_back(note);

    assemble::Measure second;
    second.index = 2;
    second.time_beats = 4;
    second.time_beat_type = 4;
    assemble::Beat rest;
    rest.duration = assemble::DurationValue::kWhole;
    rest.kind = assemble::BeatKind::kRest;
    second.beats.push_back(rest);

    document.measures = {first, second};
    return document;
}

// 覆盖子集里每个分支：附点、十六分、ghost、dead、tie、滑音、5 弦、换拍号、换调号、反复。
assemble::ScoreDocument features_document() {
    assemble::ScoreDocument document;
    document.header.title = "TestScore";
    document.header.artist = "AIAOMR";
    document.header.string_count = 5;
    document.header.tuning = {23, 28, 33, 38, 43};  // B0 E1 A1 D2 G2
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 96;

    assemble::Measure first;
    first.index = 1;
    first.repeat_open = true;
    assemble::Beat dotted;
    dotted.duration = assemble::DurationValue::kEighth;
    dotted.dotted = true;
    dotted.notes.push_back(assemble::Note{1, 3, assemble::NoteKind::kNormal, false, {}});
    assemble::Beat sixteenth;
    sixteenth.duration = assemble::DurationValue::kSixteenth;
    assemble::Note slide{2,
                         5,
                         assemble::NoteKind::kNormal,
                         false,
                         {assemble::SlideKind::kOutUpwards, assemble::SlideKind::kIntoFromBelow}};
    sixteenth.notes.push_back(slide);
    assemble::Beat ghost;
    ghost.duration = assemble::DurationValue::kQuarter;
    ghost.notes.push_back(assemble::Note{3, 7, assemble::NoteKind::kNormal, true, {}});
    ghost.notes.push_back(assemble::Note{4, 9, assemble::NoteKind::kNormal, false, {}});
    assemble::Beat half_rest;
    half_rest.duration = assemble::DurationValue::kHalf;
    half_rest.kind = assemble::BeatKind::kRest;
    first.beats = {dotted, sixteenth, ghost, half_rest};

    assemble::Measure second;
    second.index = 2;
    assemble::Beat attack;
    attack.duration = assemble::DurationValue::kQuarter;
    attack.notes.push_back(assemble::Note{3, 9, assemble::NoteKind::kNormal, false, {}});
    assemble::Beat tied;
    tied.duration = assemble::DurationValue::kQuarter;
    tied.notes.push_back(assemble::Note{3, 9, assemble::NoteKind::kTie, false, {}});
    assemble::Beat dead;
    dead.duration = assemble::DurationValue::kQuarter;
    dead.notes.push_back(assemble::Note{4, 0, assemble::NoteKind::kDead, false, {}});
    assemble::Beat quarter_rest;
    quarter_rest.duration = assemble::DurationValue::kQuarter;
    quarter_rest.kind = assemble::BeatKind::kRest;
    second.beats = {attack, tied, dead, quarter_rest};

    assemble::Measure third;
    third.index = 3;
    third.time_beats = 3;
    third.key_fifths = -2;   // Bb major
    third.repeat_close = 2;
    third.repeat_alternative = 1;
    assemble::Beat half;
    half.duration = assemble::DurationValue::kHalf;
    half.notes.push_back(assemble::Note{5, 12, assemble::NoteKind::kNormal, false, {}});
    assemble::Beat rest3;
    rest3.duration = assemble::DurationValue::kQuarter;
    rest3.kind = assemble::BeatKind::kRest;
    third.beats = {half, rest3};

    assemble::Measure fourth;
    fourth.index = 4;
    fourth.time_beats = 6;
    fourth.time_beat_type = 8;
    fourth.key_fifths = -2;
    assemble::Beat dotted_quarter;
    dotted_quarter.duration = assemble::DurationValue::kQuarter;
    dotted_quarter.dotted = true;
    dotted_quarter.notes.push_back(assemble::Note{1, 0, assemble::NoteKind::kNormal, false, {}});
    assemble::Beat dotted_rest;
    dotted_rest.duration = assemble::DurationValue::kQuarter;
    dotted_rest.dotted = true;
    dotted_rest.kind = assemble::BeatKind::kRest;
    fourth.beats = {dotted_quarter, dotted_rest};

    document.measures = {first, second, third, fourth};
    return document;
}

fs::path output_path(const std::string& name) {
    return fs::current_path() / name;
}

}  // namespace

TEST_CASE("writers: 最小两小节谱写出 GP5，带 GP5 文件头", "[writers][gp5]") {
    const assemble::ScoreDocument document = minimal_document();
    const fs::path path = output_path("writers_minimal.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().measures == 2);
    CHECK(result.value().bytes > 0);

    const std::vector<std::uint8_t> bytes = read_bytes(path);
    REQUIRE(bytes.size() == result.value().bytes);
    REQUIRE(bytes.size() > 32);
    CHECK(bytes[0] == 0x18);
    const std::string header(bytes.begin() + 1, bytes.begin() + 25);
    CHECK(header == "FICHIER GUITAR PRO v5.10");
    // 与 PyGuitarPro 0.11 对同一文档写出的字节相同；改编码器时这个 sha 会变，
    // 必须重新跑一遍 oracle 比对（见 docs/spec/gp5_format_notes.md §8）。
    CHECK(common::sha256_hex(std::span<const std::uint8_t>(bytes)) ==
          "c11f93c887c19a537f7719c46648c55d5545430eea0a38546c2662dde9c68153");

    std::error_code error;
    fs::remove(path, error);
}

TEST_CASE("writers: 编码层拒绝超长标题/beat text 且不落盘", "[writers][gp5][error]") {
    const fs::path path = output_path("writers_long_text.gp5");
    std::error_code ignored;
    fs::remove(path, ignored);

    SECTION("标题 256 字节") {
        assemble::ScoreDocument document = minimal_document();
        document.header.title = std::string(256, 'x');
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("255") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("beat text 256 字节") {
        assemble::ScoreDocument document = minimal_document();
        document.measures[0].beats[0].text = std::string(256, 'x');
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("beat text") != std::string::npos);
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("255 字节上限本身允许写出") {
        assemble::ScoreDocument document = minimal_document();
        document.header.title = std::string(255, 'x');
        document.measures[0].beats[0].text = std::string(255, 'y');
        const auto result = writers::write_gp5(document, path);
        REQUIRE(result.ok());
        CHECK(result.value().bytes > 0);
        CHECK(fs::exists(path));
        fs::remove(path, ignored);
    }
}

TEST_CASE("writers: 子集特性覆盖", "[writers][gp5]") {
    const assemble::ScoreDocument document = features_document();
    const fs::path path = output_path("writers_features.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().measures == 4);
    CHECK(result.value().warnings.empty());

    const std::vector<std::uint8_t> bytes = read_bytes(path);
    CHECK(common::sha256_hex(std::span<const std::uint8_t>(bytes)) ==
          "a4f1acb8134e2921f3dfe6c55939a7d03d577f3924d6f1a3d9ed48bf59b8df99");

    std::error_code error;
    fs::remove(path, error);
}

#ifdef _WIN32
TEST_CASE("writers: cp936 中文标题按 GBK 写出", "[writers][gp5][encoding]") {
    assemble::ScoreDocument document = minimal_document();
    document.header.title = "测试谱";
    const fs::path path = output_path("writers_cp936.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    const std::vector<std::uint8_t> bytes = read_bytes(path);
    const std::vector<std::uint8_t> expected = {0xB2, 0xE2, 0xCA, 0xD4, 0xC6, 0xD7};
    CHECK(std::search(bytes.begin(), bytes.end(), expected.begin(), expected.end()) !=
          bytes.end());

    std::error_code error;
    fs::remove(path, error);
}
#endif

TEST_CASE("writers: score_doc JSON 往返后写出字节一致", "[writers][json]") {
    const assemble::ScoreDocument document = features_document();
    const auto parsed = assemble::from_json(assemble::to_json(document));
    REQUIRE(parsed.ok());
    const fs::path first = output_path("writers_roundtrip_a.gp5");
    const fs::path second = output_path("writers_roundtrip_b.gp5");
    REQUIRE(writers::write_gp5(document, first).ok());
    REQUIRE(writers::write_gp5(parsed.value(), second).ok());
    CHECK(read_bytes(first) == read_bytes(second));

    std::error_code error;
    fs::remove(first, error);
    fs::remove(second, error);
}

TEST_CASE("writers: score_doc JSON 往返保留 slur", "[writers][json][slur]") {
    assemble::ScoreDocument document = minimal_document();
    document.measures[0].beats[0].notes[0].slur = true;
    const auto parsed = assemble::from_json(assemble::to_json(document));
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value().measures.size() == document.measures.size());
    CHECK(parsed.value().measures[0].beats[0].notes[0].slur);
}

TEST_CASE("writers: score_doc JSON 未知枚举/缺字段返回 E_WRITE", "[writers][json][error]") {
    SECTION("未知时值") {
        common::Json json = assemble::to_json(minimal_document());
        json["measures"][0]["beats"][0]["duration"] = "triplet";
        const auto parsed = assemble::from_json(json);
        REQUIRE_FALSE(parsed.ok());
        CHECK(parsed.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("缺 header") {
        common::Json json = assemble::to_json(minimal_document());
        json.erase("header");
        const auto parsed = assemble::from_json(json);
        REQUIRE_FALSE(parsed.ok());
    }
    SECTION("schema_version 不是 1") {
        common::Json json = assemble::to_json(minimal_document());
        json["schema_version"] = 2;
        const auto parsed = assemble::from_json(json);
        REQUIRE_FALSE(parsed.ok());
    }
}

TEST_CASE("writers: 空小节允许写出并给 warning", "[writers][gp5]") {
    assemble::ScoreDocument document = minimal_document();
    assemble::Measure empty;
    empty.index = 3;
    empty.time_beats = 4;
    empty.time_beat_type = 4;
    document.measures.push_back(empty);

    const fs::path path = output_path("writers_empty_measure.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().measures == 3);
    int empty_warnings = 0;
    for (const std::string& warning : result.value().warnings) {
        if (warning.find("空小节") != std::string::npos) {
            ++empty_warnings;
        }
    }
    CHECK(empty_warnings == 1);
    // 空小节可写出，但必须结构化暴露“不完整”，不能静默当成功。
    CHECK(result.value().lossy);
    CHECK(has_lossy_code(result.value(), "empty_measure"));
    CHECK(has_lossy_code(result.value(), "duration_sum_mismatch"));

    std::error_code error;
    fs::remove(path, error);
}

TEST_CASE("writers: 失败 beat 写空占位 + text 标记并计数", "[writers][gp5]") {
    assemble::ScoreDocument document = features_document();
    assemble::Measure measure;
    measure.index = 5;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    assemble::Beat unknown;
    unknown.duration = assemble::DurationValue::kQuarter;
    unknown.kind = assemble::BeatKind::kEmpty;
    unknown.text = "UNREADABLE: glyph";
    measure.beats.push_back(unknown);
    document.measures.push_back(measure);

    const fs::path path = output_path("writers_empty_beat.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().incomplete_beats == 1);
    CHECK(result.value().lossy);
    CHECK(has_lossy_code(result.value(), "incomplete_beat"));
    bool marked = false;
    for (const std::string& warning : result.value().warnings) {
        if (warning.find("空占位 beat") != std::string::npos) {
            marked = true;
        }
    }
    CHECK(marked);

    const std::vector<std::uint8_t> bytes = read_bytes(path);
    const std::string marker = "UNREADABLE: glyph";
    CHECK(std::search(bytes.begin(), bytes.end(), marker.begin(), marker.end()) !=
          bytes.end());

    std::error_code error;
    fs::remove(path, error);
}
