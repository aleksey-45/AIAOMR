// writers：GP5 子集编码的最小闭环。字节布局见 docs/spec/gp5_format_notes.md；
// 真正“写得对不对”由 Python oracle（PyGuitarPro parse）在集成测试里判，这里只守
// 结构、确定性和错误路径。
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"

namespace common = aiaomr::common;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

namespace {

writers::ScoreDocument minimal_document() {
    writers::ScoreDocument document;
    document.header.title = "Test";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};  // 低音弦在前：E1 A1 D2 G2
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;

    writers::Measure first;
    first.index = 1;
    first.time_beats = 4;
    first.time_beat_type = 4;
    writers::Beat note;
    note.duration = writers::DurationValue::kQuarter;
    note.notes.push_back(writers::Note{1, 3, writers::NoteKind::kNormal, false, {}});
    first.beats.push_back(note);

    writers::Measure second;
    second.index = 2;
    second.time_beats = 4;
    second.time_beat_type = 4;
    writers::Beat rest;
    rest.duration = writers::DurationValue::kWhole;
    rest.kind = writers::BeatKind::kRest;
    second.beats.push_back(rest);

    document.measures = {first, second};
    return document;
}

// 覆盖子集里每个分支：附点、十六分、ghost、dead、tie、滑音、5 弦、换拍号、换调号、反复。
writers::ScoreDocument features_document() {
    writers::ScoreDocument document;
    document.header.title = "TestScore";
    document.header.artist = "AIAOMR";
    document.header.string_count = 5;
    document.header.tuning = {23, 28, 33, 38, 43};  // B0 E1 A1 D2 G2
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 96;

    writers::Measure first;
    first.index = 1;
    first.repeat_open = true;
    writers::Beat dotted;
    dotted.duration = writers::DurationValue::kEighth;
    dotted.dotted = true;
    dotted.notes.push_back(writers::Note{1, 3, writers::NoteKind::kNormal, false, {}});
    writers::Beat sixteenth;
    sixteenth.duration = writers::DurationValue::kSixteenth;
    writers::Note slide{2, 5, writers::NoteKind::kNormal, false,
                        {writers::SlideKind::kOutUpwards, writers::SlideKind::kIntoFromBelow}};
    sixteenth.notes.push_back(slide);
    writers::Beat ghost;
    ghost.duration = writers::DurationValue::kQuarter;
    ghost.notes.push_back(writers::Note{3, 7, writers::NoteKind::kNormal, true, {}});
    ghost.notes.push_back(writers::Note{4, 9, writers::NoteKind::kNormal, false, {}});
    writers::Beat half_rest;
    half_rest.duration = writers::DurationValue::kHalf;
    half_rest.kind = writers::BeatKind::kRest;
    first.beats = {dotted, sixteenth, ghost, half_rest};

    writers::Measure second;
    second.index = 2;
    writers::Beat attack;
    attack.duration = writers::DurationValue::kQuarter;
    attack.notes.push_back(writers::Note{3, 9, writers::NoteKind::kNormal, false, {}});
    writers::Beat tied;
    tied.duration = writers::DurationValue::kQuarter;
    tied.notes.push_back(writers::Note{3, 9, writers::NoteKind::kTie, false, {}});
    writers::Beat dead;
    dead.duration = writers::DurationValue::kQuarter;
    dead.notes.push_back(writers::Note{4, 0, writers::NoteKind::kDead, false, {}});
    writers::Beat quarter_rest;
    quarter_rest.duration = writers::DurationValue::kQuarter;
    quarter_rest.kind = writers::BeatKind::kRest;
    second.beats = {attack, tied, dead, quarter_rest};

    writers::Measure third;
    third.index = 3;
    third.time_beats = 3;
    third.key_fifths = -2;   // Bb major
    third.repeat_close = 2;
    third.repeat_alternative = 1;
    writers::Beat half;
    half.duration = writers::DurationValue::kHalf;
    half.notes.push_back(writers::Note{5, 12, writers::NoteKind::kNormal, false, {}});
    writers::Beat rest3;
    rest3.duration = writers::DurationValue::kQuarter;
    rest3.kind = writers::BeatKind::kRest;
    third.beats = {half, rest3};

    writers::Measure fourth;
    fourth.index = 4;
    fourth.time_beats = 6;
    fourth.time_beat_type = 8;
    fourth.key_fifths = -2;
    writers::Beat dotted_quarter;
    dotted_quarter.duration = writers::DurationValue::kQuarter;
    dotted_quarter.dotted = true;
    dotted_quarter.notes.push_back(writers::Note{1, 0, writers::NoteKind::kNormal, false, {}});
    writers::Beat dotted_rest;
    dotted_rest.duration = writers::DurationValue::kQuarter;
    dotted_rest.dotted = true;
    dotted_rest.kind = writers::BeatKind::kRest;
    fourth.beats = {dotted_quarter, dotted_rest};

    document.measures = {first, second, third, fourth};
    return document;
}

std::vector<std::uint8_t> read_bytes(const fs::path& path) {    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

fs::path output_path(const std::string& name) {
    return fs::current_path() / name;
}

bool has_lossy(const writers::WriteResult& result, const std::string& code) {
    for (const writers::LossyReason& reason : result.lossy_reasons) {
        if (reason.code == code) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("writers: 最小两小节谱写出 GP5，带 GP5 文件头", "[writers][gp5]") {
    const writers::ScoreDocument document = minimal_document();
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

TEST_CASE("writers: 子集特性覆盖", "[writers][gp5]") {
    const writers::ScoreDocument document = features_document();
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

TEST_CASE("writers: score_doc.json 中间导出", "[writers][dump]") {
    const writers::ScoreDocument document = features_document();
    const auto json = writers::to_json(document);
    CHECK(json.at("schema_version").get<int>() == 1);
    CHECK(json.at("measures").size() == 4);
    CHECK(json.at("header").at("tuning").size() == 5);
    CHECK(json.at("measures")[0].at("beats")[0].at("duration") == "eighth");
    CHECK(json.at("measures")[1].at("beats")[1].at("notes")[0].at("type") == "tie");
    CHECK(json.at("measures")[0].at("beats")[1].at("notes")[0].at("slides").size() == 2);

    const fs::path dir = fs::current_path() / "writers_dump";
    writers::dump(document, common::DumpOptions{dir, false, true});
    REQUIRE(fs::exists(dir / "score_doc.json"));
    const auto parsed = common::parse_json_file(dir / "score_doc.json");
    REQUIRE(parsed.ok());
    CHECK(parsed.value().at("measures").size() == 4);

    std::error_code error;
    fs::remove_all(dir, error);
}

#ifdef _WIN32
TEST_CASE("writers: cp936 中文标题按 GBK 写出", "[writers][gp5][encoding]") {
    writers::ScoreDocument document = minimal_document();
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
#else
TEST_CASE("writers: 非 Windows 构建拒绝非 ASCII 文本", "[writers][gp5][encoding]") {
    writers::ScoreDocument document = minimal_document();
    document.header.title = "测试谱";
    const auto result = writers::write_gp5(document, output_path("writers_cp936.gp5"));
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kWriteFailed);
}
#endif

TEST_CASE("writers: score_doc JSON 往返后写出字节一致", "[writers][json]") {
    const writers::ScoreDocument document = features_document();
    const auto parsed = writers::from_json(writers::to_json(document));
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

TEST_CASE("writers: score_doc JSON 未知枚举/缺字段返回 E_WRITE", "[writers][json][error]") {
    SECTION("未知时值") {
        common::Json json = writers::to_json(minimal_document());
        json["measures"][0]["beats"][0]["duration"] = "triplet";
        const auto parsed = writers::from_json(json);
        REQUIRE_FALSE(parsed.ok());
        CHECK(parsed.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("缺 header") {
        common::Json json = writers::to_json(minimal_document());
        json.erase("header");
        const auto parsed = writers::from_json(json);
        REQUIRE_FALSE(parsed.ok());
    }
    SECTION("schema_version 不是 1") {
        common::Json json = writers::to_json(minimal_document());
        json["schema_version"] = 2;
        const auto parsed = writers::from_json(json);
        REQUIRE_FALSE(parsed.ok());
    }
}

TEST_CASE("writers: 空小节允许写出并给 warning", "[writers][gp5]") {
    writers::ScoreDocument document = minimal_document();
    writers::Measure empty;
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
    CHECK(has_lossy(result.value(), "empty_measure"));
    CHECK(has_lossy(result.value(), "duration_sum_mismatch"));

    std::error_code error;
    fs::remove(path, error);
}

TEST_CASE("writers: 失败 beat 写空占位 + text 标记并计数", "[writers][gp5]") {
    writers::ScoreDocument document = features_document();
    writers::Measure measure;
    measure.index = 5;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    writers::Beat unknown;
    unknown.duration = writers::DurationValue::kQuarter;
    unknown.kind = writers::BeatKind::kEmpty;
    unknown.text = "UNREADABLE: glyph";
    measure.beats.push_back(unknown);
    document.measures.push_back(measure);

    const fs::path path = output_path("writers_empty_beat.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().incomplete_beats == 1);
    CHECK(result.value().lossy);
    CHECK(has_lossy(result.value(), "incomplete_beat"));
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

TEST_CASE("writers: 同一文档两次写出逐字节一致", "[writers][gp5]") {
    const writers::ScoreDocument document = minimal_document();
    const fs::path first = output_path("writers_a.gp5");
    const fs::path second = output_path("writers_b.gp5");
    REQUIRE(writers::write_gp5(document, first).ok());
    REQUIRE(writers::write_gp5(document, second).ok());
    CHECK(read_bytes(first) == read_bytes(second));

    std::error_code error;
    fs::remove(first, error);
    fs::remove(second, error);
}

TEST_CASE("writers: 非法文档返回 E_WRITE 且不产出文件", "[writers][gp5][error]") {
    const fs::path path = output_path("writers_invalid.gp5");
    SECTION("空 measures") {
        writers::ScoreDocument document;
        document.header.string_count = 4;
        document.header.tuning = {28, 33, 38, 43};
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("弦号越界") {
        writers::ScoreDocument document = minimal_document();
        document.measures[0].beats[0].notes[0].string = 5;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("同拍同弦重复") {
        writers::ScoreDocument document = minimal_document();
        document.measures[0].beats[0].notes.push_back(
            writers::Note{1, 5, writers::NoteKind::kNormal, false, {}});
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
    }
    SECTION("8 弦超出 GP5 上限") {
        writers::ScoreDocument document = minimal_document();
        document.header.string_count = 8;
        document.header.tuning = {23, 28, 33, 38, 43, 48, 53, 58};
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("normal beat 没有音符（不自动补休止）") {
        writers::ScoreDocument document = minimal_document();
        document.measures[0].beats[0].notes.clear();
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("rest beat 带音符") {
        writers::ScoreDocument document = minimal_document();
        document.measures[1].beats[0].notes.push_back(
            writers::Note{1, 3, writers::NoteKind::kNormal, false, {}});
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
    }
    SECTION("empty beat 带音符") {
        writers::ScoreDocument document = minimal_document();
        document.measures[1].beats[0].kind = writers::BeatKind::kEmpty;
        document.measures[1].beats[0].notes.push_back(
            writers::Note{1, 3, writers::NoteKind::kNormal, false, {}});
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
    }
    SECTION("repeat_close 非法") {
        writers::ScoreDocument document = minimal_document();
        document.measures[0].repeat_close = 1;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("tie 找不到前一个音") {
        writers::ScoreDocument document = minimal_document();
        writers::Beat tied;
        tied.duration = writers::DurationValue::kQuarter;
        tied.notes.push_back(writers::Note{2, 7, writers::NoteKind::kTie, false, {}});
        document.measures[1].beats.push_back(tied);
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
    }
    CHECK_FALSE(fs::exists(path));
}
