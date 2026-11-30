// writers 数据保真：lossy/lossy_reasons 结构化、strict E_WRITE、顺序校验、文本不静默截断。
// 字节布局与最小闭环在 gp5_encode_test.cpp；这里只守“成功写出的文件是否等价保真”。
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"

namespace common = aiaomr::common;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

namespace {

// 两小节 4/4、每小节 4 个四分音符：时值合计正确，严格写出应为无损。
writers::ScoreDocument valid_document() {
    writers::ScoreDocument document;
    document.header.title = "Fidelity";
    document.header.artist = "AIAOMR";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.fret_count = 24;
    document.header.clef_transpose = -12;
    document.header.tempo = 120;
    for (int index = 1; index <= 2; ++index) {
        writers::Measure measure;
        measure.index = index;
        measure.time_beats = 4;
        measure.time_beat_type = 4;
        for (int beat = 0; beat < 4; ++beat) {
            writers::Beat note;
            note.duration = writers::DurationValue::kQuarter;
            note.notes.push_back(writers::Note{1, beat, writers::NoteKind::kNormal, false, {}});
            measure.beats.push_back(std::move(note));
        }
        document.measures.push_back(std::move(measure));
    }
    return document;
}

// 第一小节只留一个四分音符：可写出，但时值合计 != 拍号。
writers::ScoreDocument short_measure_document() {
    writers::ScoreDocument document = valid_document();
    document.measures.front().beats.resize(1);
    return document;
}

fs::path output_path(const std::string& name) { return fs::current_path() / name; }

bool has_lossy(const writers::WriteResult& result, const std::string& code) {
    for (const writers::LossyReason& reason : result.lossy_reasons) {
        if (reason.code == code) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("writers: 时值合计与拍号不符标 lossy", "[writers][gp5][lossy]") {
    const writers::ScoreDocument document = short_measure_document();
    const fs::path path = output_path("writers_duration_mismatch.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE(result.ok());
    CHECK(result.value().lossy);
    CHECK(has_lossy(result.value(), "duration_sum_mismatch"));
    CHECK_FALSE(has_lossy(result.value(), "empty_measure"));

    std::error_code error;
    fs::remove(path, error);
}

TEST_CASE("writers: strict 对完整文档正常写出", "[writers][gp5][strict]") {
    const writers::ScoreDocument document = valid_document();
    const fs::path path = output_path("writers_strict_ok.gp5");
    writers::WriteOptions options;
    options.strict = true;
    const auto result = writers::write_gp5(document, path, options);
    REQUIRE(result.ok());
    CHECK_FALSE(result.value().lossy);
    CHECK(result.value().lossy_reasons.empty());
    CHECK(fs::exists(path));

    std::error_code error;
    fs::remove(path, error);
}

TEST_CASE("writers: strict 对有损文档返回 E_WRITE 且不落盘", "[writers][gp5][strict]") {
    const fs::path path = output_path("writers_strict_lossy.gp5");
    writers::WriteOptions options;
    options.strict = true;
    SECTION("时值合计不符") {
        const writers::ScoreDocument document = short_measure_document();
        const auto result = writers::write_gp5(document, path, options);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
        CHECK(result.error().message.find("strict") != std::string::npos);
        CHECK(result.error().message.find("duration_sum_mismatch") != std::string::npos);
    }
    SECTION("空小节") {
        writers::ScoreDocument document = valid_document();
        writers::Measure empty;
        empty.index = 3;
        empty.time_beats = 4;
        empty.time_beat_type = 4;
        document.measures.push_back(empty);
        const auto result = writers::write_gp5(document, path, options);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("empty_measure") != std::string::npos);
    }
    SECTION("未读出 beat") {
        writers::ScoreDocument document = valid_document();
        writers::Beat unknown;
        unknown.kind = writers::BeatKind::kEmpty;
        unknown.duration = writers::DurationValue::kQuarter;
        unknown.text = "UNREADABLE";
        document.measures[1].beats[3] = unknown;
        const auto result = writers::write_gp5(document, path, options);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("incomplete_beat") != std::string::npos);
    }
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("writers: measure.index 必须等于小节序号（顺序校验）", "[writers][gp5][error]") {
    writers::ScoreDocument document = valid_document();
    document.measures[1].index = 5;
    const fs::path path = output_path("writers_index_bad.gp5");
    const auto result = writers::write_gp5(document, path);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    CHECK(result.error().message.find("index") != std::string::npos);
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("writers: source_index 顺序校验", "[writers][gp5][error]") {
    const fs::path path = output_path("writers_source_index.gp5");
    SECTION("单调不减（多小节展开重复值）通过") {
        writers::ScoreDocument document = valid_document();
        document.measures[0].source_index = 1;
        document.measures[1].source_index = 1;  // 多小节展开共享来源
        const auto result = writers::write_gp5(document, path);
        REQUIRE(result.ok());
        std::error_code error;
        fs::remove(path, error);
    }
    SECTION("乱序 source_index 返回 E_WRITE") {
        writers::ScoreDocument document = valid_document();
        document.measures[0].source_index = 2;
        document.measures[1].source_index = 1;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().message.find("source_index") != std::string::npos);
    }
    SECTION("已知来源后出现 0 返回 E_WRITE") {
        writers::ScoreDocument document = valid_document();
        document.measures[0].source_index = 1;
        document.measures[1].source_index = 0;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
    }
    CHECK_FALSE(fs::exists(path));
}

// P2-1：可变文本超 255 字节必须 E_WRITE，不能静默截断成“看起来成功”的文件。
TEST_CASE("writers: 超长可变文本返回 E_WRITE（不静默截断）", "[writers][gp5][encoding]") {
    const fs::path path = output_path("writers_long_text.gp5");
    const std::string too_long(256, 'A');
    SECTION("title") {
        writers::ScoreDocument document = valid_document();
        document.header.title = too_long;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("artist") {
        writers::ScoreDocument document = valid_document();
        document.header.artist = too_long;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
    }
    SECTION("beat text") {
        writers::ScoreDocument document = valid_document();
        document.measures[0].beats[0].text = too_long;
        const auto result = writers::write_gp5(document, path);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kWriteFailed);
    }
    CHECK_FALSE(fs::exists(path));
}
