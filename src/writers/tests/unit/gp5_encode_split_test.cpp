// writers GP5 编码拆分边界：flags/时值/弦号 helper 契约、组合字节回归与编码层错误路径。
// 完整字节布局见 gp5_encode_test.cpp；这里锁拆分后每个纯 helper 与编码层错误文案。
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "io.hpp"

#include "../../gp5/encode.hpp"

namespace common = aiaomr::common;
namespace writers = aiaomr::writers;
namespace detail = aiaomr::writers::detail;
namespace fs = std::filesystem;

using aiaomr::test_support::read_bytes;

namespace {

fs::path output_path(const std::string& name) {
    return fs::current_path() / name;
}

writers::ScoreDocument valid_document() {
    writers::ScoreDocument document;
    document.header.title = "Encode";
    document.header.artist = "AIAOMR";
    document.header.tabber = "p2-3";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;
    writers::Measure measure;
    measure.index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    for (int fret = 0; fret < 4; ++fret) {
        writers::Beat beat;
        beat.duration = writers::DurationValue::kQuarter;
        beat.notes.push_back(writers::Note{1, fret, writers::NoteKind::kNormal, false, {}});
        measure.beats.push_back(std::move(beat));
    }
    document.measures.push_back(std::move(measure));
    return document;
}

// 小节线 double/final、反复起止/结尾、换拍换调、附点、beat text、ghost、滑音、tie 全覆盖。
writers::ScoreDocument split_probe_document() {
    writers::ScoreDocument document;
    document.header.title = "SplitProbe";
    document.header.artist = "AIAOMR";
    document.header.tabber = "p2-3";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 112;

    writers::Beat chord;
    chord.duration = writers::DurationValue::kQuarter;
    chord.notes.push_back(writers::Note{1, 3, writers::NoteKind::kNormal, false, {}});
    chord.notes.push_back(
        writers::Note{3,
                      5,
                      writers::NoteKind::kNormal,
                      false,
                      {writers::SlideKind::kOutUpwards, writers::SlideKind::kIntoFromBelow}});
    writers::Beat ghost;
    ghost.duration = writers::DurationValue::kQuarter;
    ghost.notes.push_back(writers::Note{2, 7, writers::NoteKind::kNormal, true, {}});
    writers::Beat marked;
    marked.duration = writers::DurationValue::kQuarter;
    marked.dotted = true;
    marked.text = "T";
    marked.notes.push_back(writers::Note{4, 0, writers::NoteKind::kNormal, false, {}});
    writers::Beat tail;
    tail.duration = writers::DurationValue::kEighth;
    tail.notes.push_back(writers::Note{1, 12, writers::NoteKind::kNormal, false, {}});
    writers::Measure first;
    first.index = 1;
    first.source_index = 1;
    first.repeat_open = true;
    first.barline = writers::BarlineStyle::kDouble;
    first.beats = {chord, ghost, marked, tail};

    writers::Beat attack;
    attack.duration = writers::DurationValue::kQuarter;
    attack.notes.push_back(writers::Note{3, 5, writers::NoteKind::kNormal, false, {}});
    attack.notes.push_back(writers::Note{1, 3, writers::NoteKind::kNormal, false, {}});
    writers::Beat tied;
    tied.duration = writers::DurationValue::kQuarter;
    tied.notes.push_back(writers::Note{3, 5, writers::NoteKind::kTie, false, {}});
    writers::Beat rest;
    rest.duration = writers::DurationValue::kQuarter;
    rest.kind = writers::BeatKind::kRest;
    writers::Measure second;
    second.index = 2;
    second.source_index = 2;
    second.repeat_close = 2;
    second.repeat_alternative = 1;
    second.barline = writers::BarlineStyle::kFinal;
    second.beats = {attack, tied, rest, rest};

    writers::Beat half;
    half.duration = writers::DurationValue::kHalf;
    half.notes.push_back(writers::Note{1, 0, writers::NoteKind::kNormal, false, {}});
    writers::Beat final_rest;
    final_rest.duration = writers::DurationValue::kQuarter;
    final_rest.kind = writers::BeatKind::kRest;
    writers::Measure third;
    third.index = 3;
    third.source_index = 3;
    third.time_beats = 3;
    third.time_beat_type = 4;
    third.key_fifths = -2;
    third.key_major = false;
    third.beats = {half, final_rest};
    document.measures = {first, second, third};
    return document;
}

} // namespace

TEST_CASE("writers: 小节线/结尾/换拍换调组合写出字节与拆分前一致", "[writers][gp5][split]") {
    const writers::ScoreDocument document = split_probe_document();
    const fs::path path = output_path("writers_split_probe.gp5");
    std::error_code ignored;
    fs::remove(path, ignored);
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().measures == 3);
    CHECK(result.value().bytes == 1574);
    CHECK_FALSE(result.value().lossy);
    REQUIRE(result.value().warnings.size() == 1);
    CHECK(result.value().warnings.front() == "measure 1 beat 3: beat text 标记（T）");
    // 与旧编码器对同一 ScoreDocument JSON 写出的字节一致（含 barline double/final、
    // repeat_alternative、换拍换调、附点、beat text、ghost、滑音、tie、音符排序）。
    CHECK(common::sha256_hex(std::span<const std::uint8_t>(read_bytes(path))) ==
          "20da0599b6f46a5ed0f829541bae5b9fd5910a0f6738acb3f6c88a9fc08a639f");
    fs::remove(path, ignored);
}

TEST_CASE("writers: 编码层拒绝超长标题/beat text 且不落盘", "[writers][gp5][split][error]") {
    const fs::path path = output_path("writers_split_long.gp5");
    std::error_code ignored;
    fs::remove(path, ignored);

    SECTION("标题 256 字节") {
        writers::ScoreDocument document = valid_document();
        document.header.title = std::string(256, 'x');
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message == "title/artist/tabber 超过 GP5 的 255 字节上限");
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("beat text 256 字节") {
        writers::ScoreDocument document = valid_document();
        document.measures[0].beats[0].text = std::string(256, 'x');
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message == "beat text 超过 GP5 的 255 字节上限");
        CHECK_FALSE(fs::exists(path));
    }
    SECTION("255 字节上限本身允许写出") {
        writers::ScoreDocument document = valid_document();
        document.header.title = std::string(255, 'x');
        document.measures[0].beats[0].text = std::string(255, 'y');
        const auto result = writers::write_gp5(document, path);
        REQUIRE(result.ok());
        CHECK(result.value().bytes > 0);
        CHECK(fs::exists(path));
        fs::remove(path, ignored);
    }
}

TEST_CASE("writers: 编码层拒绝单拍超过 7 个音符", "[writers][gp5][split][error]") {
    writers::ScoreDocument document = valid_document();
    writers::Beat& beat = document.measures[0].beats[0];
    beat.notes.clear();
    for (int string = 1; string <= 8; ++string) {
        beat.notes.push_back(writers::Note{string, 0, writers::NoteKind::kNormal, false, {}});
    }
    const auto encoded = detail::encode_gp5(document);
    REQUIRE_FALSE(encoded.ok());
    CHECK(encoded.error().code == common::ErrorCode::kWriteFailed);
    CHECK(encoded.error().message == "beat 音符数超过 7");
}
