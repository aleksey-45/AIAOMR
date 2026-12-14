// writers 写层 validate：tie 前驱状态（休止/空拍/dead/跨事件）与跨小节/和弦 tie 回归。
#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace common = aiaomr::common;
namespace writers = aiaomr::writers;

namespace {

// validate/write 路径探针：写当前目录下的临时 gp5，失败（E_WRITE）不会落盘。
std::filesystem::path tie_probe_path(const std::string& name) {
    return std::filesystem::current_path() / ("writers_tie_" + name + ".gp5");
}

common::Result<writers::WriteResult> write_tie_probe(const writers::ScoreDocument& document,
                                                     const std::string& name,
                                                     const writers::WriteOptions& options = {}) {
    const std::filesystem::path path = tie_probe_path(name);
    std::error_code error;
    std::filesystem::remove(path, error);
    return writers::write_gp5(document, path, options);
}

void remove_tie_probe(const std::string& name) {
    std::error_code error;
    std::filesystem::remove(tie_probe_path(name), error);
}

writers::Beat quarter_note(int string, int fret,
                           writers::NoteKind kind = writers::NoteKind::kNormal) {
    writers::Beat beat;
    beat.duration = writers::DurationValue::kQuarter;
    beat.notes.push_back(writers::Note{string, fret, kind, false, {}});
    return beat;
}

writers::Beat quarter_rest() {
    writers::Beat beat;
    beat.duration = writers::DurationValue::kQuarter;
    beat.kind = writers::BeatKind::kRest;
    return beat;
}

writers::Beat quarter_empty() {
    writers::Beat beat;
    beat.duration = writers::DurationValue::kQuarter;
    beat.kind = writers::BeatKind::kEmpty;
    beat.text = "?";
    return beat;
}

writers::Measure score_measure(int index, std::vector<writers::Beat> beats) {
    writers::Measure measure;
    measure.index = index;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    measure.beats = std::move(beats);
    return measure;
}

writers::ScoreDocument score_document() {
    writers::ScoreDocument document;
    document.header.title = "Tie";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;
    return document;
}

} // namespace

TEST_CASE("writers validate: 休止/空拍/dead/跨事件之后的 tie 被拒绝（E_WRITE）",
          "[writers][validate][tie]") {
    SECTION("write 探针 tie_after_rest：normal → rest → tie → rest") {
        writers::ScoreDocument document = score_document();
        document.measures.push_back(
            score_measure(1, {quarter_note(1, 3), quarter_rest(),
                              quarter_note(1, 3, writers::NoteKind::kTie), quarter_rest()}));
        const std::string name = "after_rest";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("tie 找不到同弦前一个音") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(tie_probe_path(name)));
    }
    SECTION("write 探针 dead_tie：normal → dead → tie → rest") {
        writers::ScoreDocument document = score_document();
        document.measures.push_back(
            score_measure(1, {quarter_note(1, 3), quarter_note(1, 3, writers::NoteKind::kDead),
                              quarter_note(1, 3, writers::NoteKind::kTie), quarter_rest()}));
        const std::string name = "dead_tie";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("tie 找不到同弦前一个音") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(tie_probe_path(name)));
    }
    SECTION("write 探针 empty_tie：normal → empty → tie → rest") {
        writers::ScoreDocument document = score_document();
        document.measures.push_back(
            score_measure(1, {quarter_note(1, 3), quarter_empty(),
                              quarter_note(1, 3, writers::NoteKind::kTie), quarter_rest()}));
        const std::string name = "empty_tie";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("tie 找不到同弦前一个音") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(tie_probe_path(name)));
    }
    SECTION("tie 与前一同弦音不同品") {
        writers::ScoreDocument document = score_document();
        document.measures.push_back(
            score_measure(1, {quarter_note(1, 3), quarter_note(1, 5, writers::NoteKind::kTie),
                              quarter_rest(), quarter_rest()}));
        const std::string name = "fret_mismatch";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("tie 的品与前一个音不一致") != std::string::npos);
    }
    SECTION("tie 不能跨过中间的拍（与 assembler 每拍替换状态一致）") {
        writers::ScoreDocument document = score_document();
        document.measures.push_back(
            score_measure(1, {quarter_note(1, 3), quarter_note(2, 5),
                              quarter_note(1, 3, writers::NoteKind::kTie), quarter_rest()}));
        const std::string name = "skip_beat";
        const auto result = write_tie_probe(document, name);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("tie 找不到同弦前一个音") != std::string::npos);
    }
}

TEST_CASE("writers validate: 跨小节 tie、和弦局部 tie 与连续 tie 链允许写出",
          "[writers][validate][tie]") {
    SECTION("跨小节 tie（上一小节末拍 → 下一小节首拍）strict 通过") {
        writers::ScoreDocument document = score_document();
        document.measures.push_back(
            score_measure(1, {quarter_rest(), quarter_rest(), quarter_rest(), quarter_note(1, 3)}));
        document.measures.push_back(
            score_measure(2, {quarter_note(1, 3, writers::NoteKind::kTie), quarter_rest(),
                              quarter_rest(), quarter_rest()}));
        const std::string name = "cross_measure_ok";
        const auto result = write_tie_probe(document, name, writers::WriteOptions{true});
        REQUIRE(result.ok());
        CHECK(std::filesystem::exists(tie_probe_path(name)));
        remove_tie_probe(name);
    }
    SECTION("和弦里 dead 只断本弦：同拍另一根弦的 tie 仍成立") {
        writers::Beat last;
        last.duration = writers::DurationValue::kQuarter;
        last.notes = {writers::Note{1, 3, writers::NoteKind::kNormal, false, {}},
                      writers::Note{2, 5, writers::NoteKind::kNormal, false, {}}};
        writers::Beat next;
        next.duration = writers::DurationValue::kQuarter;
        next.notes = {writers::Note{1, 3, writers::NoteKind::kTie, false, {}},
                      writers::Note{2, 0, writers::NoteKind::kDead, false, {}}};
        writers::ScoreDocument document = score_document();
        document.measures.push_back(
            score_measure(1, {quarter_rest(), quarter_rest(), quarter_rest(), last}));
        document.measures.push_back(
            score_measure(2, {next, quarter_rest(), quarter_rest(), quarter_rest()}));
        const std::string name = "chord_dead_ok";
        const auto result = write_tie_probe(document, name, writers::WriteOptions{true});
        REQUIRE(result.ok());
        CHECK(std::filesystem::exists(tie_probe_path(name)));
        remove_tie_probe(name);
    }
    SECTION("连续 tie 链 normal → tie → tie 允许") {
        writers::ScoreDocument document = score_document();
        document.measures.push_back(
            score_measure(1, {quarter_note(1, 3), quarter_note(1, 3, writers::NoteKind::kTie),
                              quarter_note(1, 3, writers::NoteKind::kTie), quarter_rest()}));
        const std::string name = "tie_chain_ok";
        const auto result = write_tie_probe(document, name, writers::WriteOptions{true});
        REQUIRE(result.ok());
        CHECK(std::filesystem::exists(tie_probe_path(name)));
        remove_tie_probe(name);
    }
}
