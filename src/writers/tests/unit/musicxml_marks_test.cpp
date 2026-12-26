// writers MusicXML：语义编码与落盘——闷音/括号音 notehead、pair/单侧滑音、未配对 tie、原子落盘。
// 与 musicxml_test.cpp 的结构/诊断用例分文件，避免单文件超过档位上限。
#include <cstddef>
#include <filesystem>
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

// 单小节 staff-only canonical 文档（target=lead）。
assemble::ScoreDocument staff_document(std::vector<assemble::Beat> beats) {
    const assemble::KeySignature c_major{0, true};
    assemble::ScoreDocument document;
    document.measures = {shared_measure(1)};
    std::vector<assemble::TrackMeasure> measures;
    measures.push_back(present_measure(1, c_major, std::move(beats)));
    assemble::Track track = make_staff_track("lead", "Lead", common::Instrument::kVocal, 0, c_major,
                                             std::move(measures));
    document.tracks = {std::move(track)};
    document.target = assemble::TargetRef{"lead", 0};
    return document;
}

} // namespace

TEST_CASE("writers musicxml: 闷音/括号音写 notehead，不再静默丢语义",
          "[writers][musicxml][notehead]") {
    ScratchDir dir("writers_musicxml_notehead");
    assemble::Note dead = staff_note(40, 0, assemble::NoteKind::kDead);
    assemble::Note ghost = staff_note(43, 0);
    ghost.ghost = true;
    const assemble::ScoreDocument document =
        staff_document({note_beat(kQuarter, {dead}), note_beat(kQuarter, {ghost}),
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

TEST_CASE("writers musicxml: tie 找不到前驱记 tie_unmatched lossy（strict 拒绝）",
          "[writers][musicxml][tie][lossy]") {
    ScratchDir dir("writers_musicxml_tie_unmatched");
    // 休止切断前驱链：第三拍的 tie 找不到紧邻前拍的同音高起点。
    const assemble::ScoreDocument document = staff_document(
        {note_beat(kQuarter, {staff_note(60, 0)}), rest_beat(),
         note_beat(kQuarter, {staff_note(60, 0, assemble::NoteKind::kTie)}), rest_beat()});

    const fs::path path = dir / "tie_unmatched.musicxml";
    const auto result = writers::write_musicxml(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().lossy);
    CHECK(has_lossy_code(result.value(), "tie_unmatched"));
    const std::string xml = read_text(path);
    CHECK(xml.find("<tie") == std::string::npos);
    CHECK(xml.find("<tied") == std::string::npos);

    const fs::path strict_path = dir / "tie_unmatched_strict.musicxml";
    const auto strict = writers::write_musicxml(document, strict_path, writers::WriteOptions{true});
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK_FALSE(fs::exists(strict_path));
}
