// writers 数据保真：lossy/lossy_reasons 结构化、strict E_WRITE、顺序校验、文本不静默截断。
// 字节布局与最小闭环在 gp5_encode_test.cpp；这里只守“成功写出的文件是否等价保真”。
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace assemble = aiaomr::assemble;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

using aiaomr::test_support::has_lossy_code;

namespace {

// 两小节 4/4、每小节 4 个四分音符：时值合计正确，严格写出应为无损。
assemble::ScoreDocument valid_document() {
    assemble::ScoreDocument document;
    document.header.title = "Fidelity";
    document.header.artist = "AIAOMR";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;
    for (int index = 1; index <= 2; ++index) {
        assemble::Measure measure;
        measure.index = index;
        measure.time_beats = 4;
        measure.time_beat_type = 4;
        for (int beat = 0; beat < 4; ++beat) {
            assemble::Beat note;
            note.duration = assemble::DurationValue::kQuarter;
            note.notes.push_back(assemble::Note{1, beat, assemble::NoteKind::kNormal, false, {}});
            measure.beats.push_back(std::move(note));
        }
        document.measures.push_back(std::move(measure));
    }
    return document;
}

// 第一小节只留一个四分音符：可写出，但时值合计 != 拍号。
assemble::ScoreDocument short_measure_document() {
    assemble::ScoreDocument document = valid_document();
    document.measures.front().beats.resize(1);
    return document;
}

fs::path output_path(const std::string& name) { return fs::current_path() / name; }

}  // namespace

TEST_CASE("writers: 时值合计与拍号不符标 lossy", "[writers][gp5][lossy]") {
    const assemble::ScoreDocument document = short_measure_document();
    const fs::path path = output_path("writers_duration_mismatch.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().lossy);
    CHECK(has_lossy_code(result.value(), "duration_sum_mismatch"));
    CHECK_FALSE(has_lossy_code(result.value(), "empty_measure"));

    std::error_code error;
    fs::remove(path, error);
}

TEST_CASE("writers: strict 对有损文档返回 E_WRITE 且不落盘", "[writers][gp5][strict]") {
    const fs::path path = output_path("writers_strict_lossy.gp5");
    writers::WriteOptions options;
    options.strict = true;
    SECTION("时值合计不符") {
        const assemble::ScoreDocument document = short_measure_document();
        const auto result = writers::write_gp5(document, path, options);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("strict") != std::string::npos);
        CHECK(result.error().message.find("duration_sum_mismatch") != std::string::npos);
    }
    SECTION("空小节") {
        assemble::ScoreDocument document = valid_document();
        assemble::Measure empty;
        empty.index = 3;
        empty.time_beats = 4;
        empty.time_beat_type = 4;
        document.measures.push_back(empty);
        const auto result = writers::write_gp5(document, path, options);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("empty_measure") != std::string::npos);
    }
    SECTION("未读出 beat") {
        assemble::ScoreDocument document = valid_document();
        assemble::Beat unknown;
        unknown.kind = assemble::BeatKind::kEmpty;
        unknown.duration = assemble::DurationValue::kQuarter;
        unknown.text = "UNREADABLE";
        document.measures[1].beats[3] = unknown;
        const auto result = writers::write_gp5(document, path, options);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("incomplete_beat") != std::string::npos);
    }
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("writers: source_index 顺序校验", "[writers][gp5][error]") {
    const fs::path path = output_path("writers_source_index.gp5");
    SECTION("单调不减（多小节展开重复值）通过") {
        assemble::ScoreDocument document = valid_document();
        document.measures[0].source_index = 1;
        document.measures[1].source_index = 1;  // 多小节展开共享来源
        const auto result = writers::write_gp5(document, path);
        REQUIRE(result.ok());
        std::error_code error;
        fs::remove(path, error);
    }
    SECTION("乱序 source_index 返回 E_WRITE") {
        assemble::ScoreDocument document = valid_document();
        document.measures[0].source_index = 2;
        document.measures[1].source_index = 1;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("source_index") != std::string::npos);
    }
    SECTION("已知来源后出现 0 返回 E_WRITE") {
        assemble::ScoreDocument document = valid_document();
        document.measures[0].source_index = 1;
        document.measures[1].source_index = 0;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
    }
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("writers: 非法头部在编码前返回 E_WRITE 且不落盘", "[writers][gp5][error]") {
    assemble::ScoreDocument document = valid_document();
    document.header.tempo = 0; // 合法范围 30..320
    const fs::path path = output_path("writers_invalid_header.gp5");
    std::error_code ignored;
    fs::remove(path, ignored);

    const auto result = writers::write_gp5(document, path);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    CHECK(result.error().message.find("tempo") != std::string::npos);
    CHECK_FALSE(fs::exists(path));
}
