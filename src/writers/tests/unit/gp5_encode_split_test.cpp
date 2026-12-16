// writers GP5 编码拆分边界：flags/时值/弦号 helper 契约、组合字节回归与编码层错误路径。
// 完整字节布局见 gp5_encode_test.cpp；这里锁拆分后每个纯 helper 与编码层错误文案。
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"

#include "../../gp5/encode.hpp"
#include "../../gp5/encode_internal.hpp"

namespace common = aiaomr::common;
namespace writers = aiaomr::writers;
namespace detail = aiaomr::writers::detail;
namespace fs = std::filesystem;

namespace {

fs::path output_path(const std::string& name) {
    return fs::current_path() / name;
}

std::vector<std::uint8_t> read_bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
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

TEST_CASE("writers: GP5 时值/音符/滑音/弦号 helper 编码契约", "[writers][gp5][split]") {
    CHECK(detail::duration_code(writers::DurationValue::kWhole) == -2);
    CHECK(detail::duration_code(writers::DurationValue::kHalf) == -1);
    CHECK(detail::duration_code(writers::DurationValue::kQuarter) == 0);
    CHECK(detail::duration_code(writers::DurationValue::kEighth) == 1);
    CHECK(detail::duration_code(writers::DurationValue::kSixteenth) == 2);
    CHECK(detail::duration_code(writers::DurationValue::kThirtySecond) == 3);
    CHECK(detail::duration_code(writers::DurationValue::kSixtyFourth) == 4);

    CHECK(detail::note_type_code(writers::NoteKind::kNormal) == 1);
    CHECK(detail::note_type_code(writers::NoteKind::kTie) == 2);
    CHECK(detail::note_type_code(writers::NoteKind::kDead) == 3);

    CHECK(detail::gp_string(1, 4) == 4);
    CHECK(detail::gp_string(4, 4) == 1);
    CHECK(detail::gp_string(1, 5) == 5);
    CHECK(detail::gp_string(5, 5) == 1);

    CHECK(detail::slide_mask({}) == 0);
    CHECK(detail::slide_mask(
              {writers::SlideKind::kOutUpwards, writers::SlideKind::kIntoFromBelow}) == 0x18);
    CHECK(detail::slide_mask({writers::SlideKind::kShiftSlideTo, writers::SlideKind::kLegatoSlideTo,
                              writers::SlideKind::kOutDownwards, writers::SlideKind::kOutUpwards,
                              writers::SlideKind::kIntoFromBelow,
                              writers::SlideKind::kIntoFromAbove}) == 0x3F);

    CHECK(detail::from_channel_short(104) == 13);
    CHECK(detail::from_channel_short(64) == 8);
    CHECK(detail::from_channel_short(0) == 0);
}

TEST_CASE("writers: 小节头 flags 只在该小节变化时置位", "[writers][gp5][split]") {
    writers::Measure first;
    // 首小节恒写拍号分子/分母与调号；默认 4/4、C 大调、单小节线。
    CHECK(detail::measure_header_flags(first, nullptr) == 0x43);

    writers::Measure same = first;
    CHECK(detail::measure_header_flags(same, &first) == 0);

    writers::Measure changed = first;
    changed.time_beats = 3;
    CHECK(detail::measure_header_flags(changed, &first) == 0x01);
    changed = first;
    changed.time_beat_type = 8;
    CHECK(detail::measure_header_flags(changed, &first) == 0x02);
    changed = first;
    changed.key_fifths = -2;
    CHECK(detail::measure_header_flags(changed, &first) == 0x40);
    changed = first;
    changed.key_major = false;
    CHECK(detail::measure_header_flags(changed, &first) == 0x40);
    changed = first;
    changed.repeat_open = true;
    CHECK(detail::measure_header_flags(changed, &first) == 0x04);
    changed = first;
    changed.repeat_close = 2;
    CHECK(detail::measure_header_flags(changed, &first) == 0x08);
    changed = first;
    changed.repeat_alternative = 1;
    CHECK(detail::measure_header_flags(changed, &first) == 0x10);
    changed = first;
    changed.barline = writers::BarlineStyle::kDouble;
    CHECK(detail::measure_header_flags(changed, &first) == 0x80);
    changed.barline = writers::BarlineStyle::kFinal;
    CHECK(detail::measure_header_flags(changed, &first) == 0x80);

    writers::Measure all = first;
    all.time_beats = 6;
    all.time_beat_type = 8;
    all.key_fifths = 2;
    all.key_major = false;
    all.repeat_open = true;
    all.repeat_close = 3;
    all.repeat_alternative = 2;
    all.barline = writers::BarlineStyle::kFinal;
    CHECK(detail::measure_header_flags(all, &first) == 0xDF);

    writers::Measure head = first;
    head.repeat_open = true;
    head.repeat_close = 2;
    head.repeat_alternative = 1;
    head.barline = writers::BarlineStyle::kDouble;
    CHECK(detail::measure_header_flags(head, nullptr) == 0xDF);
}

TEST_CASE("writers: 拍 flags 覆盖附点/文本/非 normal", "[writers][gp5][split]") {
    writers::Beat plain;
    plain.notes.push_back(writers::Note{1, 0, writers::NoteKind::kNormal, false, {}});
    CHECK(detail::beat_flags(plain) == 0);

    plain.dotted = true;
    CHECK(detail::beat_flags(plain) == 0x01);

    writers::Beat text_beat;
    text_beat.text = "T";
    CHECK(detail::beat_flags(text_beat) == 0x04);

    writers::Beat rest;
    rest.kind = writers::BeatKind::kRest;
    CHECK(detail::beat_flags(rest) == 0x40);
    rest.kind = writers::BeatKind::kEmpty;
    CHECK(detail::beat_flags(rest) == 0x40);

    writers::Beat all;
    all.dotted = true;
    all.text = "T";
    all.kind = writers::BeatKind::kRest;
    CHECK(detail::beat_flags(all) == 0x45);
}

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
