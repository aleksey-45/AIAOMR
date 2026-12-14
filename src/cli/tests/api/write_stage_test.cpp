// CLI write 阶段（产品路径）端到端：stub measure -> assemble_layout -> native GP5。
// 同时覆盖 strict 失败非 0、write.done 暴露 lossy、顺序/有损原因。
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "writers.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "pipeline/write_stage.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_measures;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;

namespace {

fs::path scratch_dir() {
    const fs::path dir = fs::current_path() / "cli_write_stage_tmp";
    std::error_code error;
    fs::remove_all(dir, error);
    fs::create_directories(dir, error);
    return dir;
}

std::vector<std::uint8_t> read_bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

bool has_lossy_code(const std::vector<writers::LossyReason>& reasons, const std::string& code) {
    for (const writers::LossyReason& reason : reasons) {
        if (reason.code == code) {
            return true;
        }
    }
    return false;
}

writers::ScoreDocument complete_document() {
    // 4 个四分音符正好填满 4/4：严格写出不应有损。
    writers::ScoreDocument document;
    document.header.title = "stub";
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.tempo = 120;
    writers::Measure measure;
    measure.index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    for (int beat = 0; beat < 4; ++beat) {
        writers::Beat note;
        note.duration = writers::DurationValue::kQuarter;
        note.notes.push_back(
            writers::Note{1, static_cast<int>(beat), writers::NoteKind::kNormal, false, {}});
        measure.beats.push_back(std::move(note));
    }
    document.measures.push_back(std::move(measure));
    return document;
}

writers::ScoreDocument lossy_document() {
    // 空小节 + 时值不足：非严格可写，严格必须失败。
    writers::ScoreDocument document = complete_document();
    document.measures.front().beats.clear();
    return document;
}

} // namespace

TEST_CASE("cli write stage: stub measure -> assemble -> 真实 gp5", "[cli][write_stage]") {
    const fs::path dir = scratch_dir();
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2)};
    const measure::MeasureResult measures = make_measures({1, 2});
    const fs::path out = dir / "stub.gp5";

    const auto staged =
        aiaomr::cli::write_score(skeleton, measures, make_metadata("stub"), out, false);
    REQUIRE(staged.ok());
    const writers::WriteResult& written = staged.value().write;
    CHECK(written.measures == 2);
    CHECK(written.bytes > 0);
    REQUIRE(fs::exists(out));
    const std::vector<std::uint8_t> bytes = read_bytes(out);
    REQUIRE(bytes.size() == written.bytes);
    REQUIRE(bytes.size() > 32);
    CHECK(bytes[0] == 0x18);
    CHECK(std::string(bytes.begin() + 1, bytes.begin() + 25) == "FICHIER GUITAR PRO v5.10");

    // 没有真实节奏数据时 beats 留空，写层必须标 empty_measure（不猜休止）。
    CHECK(written.lossy);
    CHECK(has_lossy_code(written.lossy_reasons, "empty_measure"));

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("cli write stage: strict 拒绝装配有损", "[cli][write_stage][strict]") {
    const fs::path dir = scratch_dir();
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1)};
    skeleton.meta.navigations.push_back(
        skeleton::NavigationMark{1, skeleton::NavigationKind::kSegno});
    const measure::MeasureResult measures = make_measures({1});
    const fs::path out = dir / "strict_nav.gp5";

    const auto strict =
        aiaomr::cli::write_score(skeleton, measures, make_metadata("stub"), out, true);
    REQUIRE_FALSE(strict.ok());
    CHECK(strict.error().code == common::ErrorCode::kWriteFailed);
    CHECK(strict.error().message.find("装配有损") != std::string::npos);
    CHECK(strict.error().message.find("navigation_dropped") != std::string::npos);
    CHECK_FALSE(fs::exists(out));

    const auto relaxed =
        aiaomr::cli::write_score(skeleton, measures, make_metadata("stub"), out, false);
    REQUIRE(relaxed.ok());
    CHECK(relaxed.value().write.lossy);
    CHECK(has_lossy_code(relaxed.value().layout.lossy_reasons, "navigation_dropped"));
    CHECK(has_lossy_code(relaxed.value().write.lossy_reasons, "navigation_dropped"));
    CHECK(fs::exists(out));

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("cli write stage: strict 拒绝写层有损（abstain 导致的空小节）",
          "[cli][write_stage][strict]") {
    const fs::path dir = scratch_dir();
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1)};
    measure::MeasureResult measures = make_measures({1});
    // TAB 弃权 → 不猜拍/休止，beats 留空，写层标 empty_measure。
    measures.cells[0].measure->abstain = measure::Abstain{"unreadable"};
    const fs::path out = dir / "strict_empty.gp5";

    const auto staged =
        aiaomr::cli::write_score(skeleton, measures, make_metadata("stub"), out, true);
    REQUIRE_FALSE(staged.ok());
    CHECK(staged.error().message.find("empty_measure") != std::string::npos);
    CHECK_FALSE(fs::exists(out));

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("cli write stage: 显示格顺序错乱返回 E_WRITE", "[cli][write_stage][error]") {
    const fs::path dir = scratch_dir();
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(2), make_crop(1)};
    const measure::MeasureResult measures = make_measures({2, 1});
    const fs::path out = dir / "bad_order.gp5";

    const auto staged =
        aiaomr::cli::write_score(skeleton, measures, make_metadata("stub"), out, false);
    REQUIRE_FALSE(staged.ok());
    CHECK(staged.error().code == common::ErrorCode::kWriteFailed);
    CHECK_FALSE(fs::exists(out));

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("cli write: 非严格写有损文档 exit 0 且 write.done 暴露 lossy",
          "[cli][write_command][lossy]") {
    const fs::path dir = scratch_dir();
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "lossy.gp5";
    {
        std::ofstream file(score_doc, std::ios::binary | std::ios::trunc);
        REQUIRE(file);
        file << common::write_json_string(writers::to_json(lossy_document()), true) << "\n";
    }
    std::ostringstream captured;
    std::streambuf* previous = std::cout.rdbuf(captured.rdbuf());
    const int exit_code = aiaomr::cli::write_command(score_doc.string(), out, {}, 1, true, false);
    std::cout.rdbuf(previous);
    CHECK(exit_code == 0);
    CHECK(fs::exists(out));
    CHECK(captured.str().find("\"lossy\":true") != std::string::npos);
    CHECK(captured.str().find("\"lossy_reasons\"") != std::string::npos);
    CHECK(captured.str().find("empty_measure") != std::string::npos);

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("cli write: strict 有损文档 exit 非 0 且不落盘", "[cli][write_command][strict]") {
    const fs::path dir = scratch_dir();
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "strict.gp5";
    {
        std::ofstream file(score_doc, std::ios::binary | std::ios::trunc);
        REQUIRE(file);
        file << common::write_json_string(writers::to_json(lossy_document()), true) << "\n";
    }
    const int exit_code = aiaomr::cli::write_command(score_doc.string(), out, {}, 1, false, true);
    CHECK(exit_code == aiaomr::cli::kExitCodeWriteOrTool);
    CHECK_FALSE(fs::exists(out));

    std::error_code error;
    fs::remove_all(dir, error);
}

// --------------------------- P0-10/P0-11：事件与退出码契约 ---------------------------

namespace {

// 把 stdout/stderr 临时重定向到字符串，用于断言事件流与错误输出；析构时恢复。
struct StreamCapture {
    std::ostringstream out;
    std::ostringstream err;
    std::streambuf* old_out{nullptr};
    std::streambuf* old_err{nullptr};
    StreamCapture() {
        old_out = std::cout.rdbuf(out.rdbuf());
        old_err = std::cerr.rdbuf(err.rdbuf());
    }
    ~StreamCapture() {
        std::cout.rdbuf(old_out);
        std::cerr.rdbuf(old_err);
    }
    StreamCapture(const StreamCapture&) = delete;
    StreamCapture& operator=(const StreamCapture&) = delete;
};

std::vector<common::Json> parse_event_lines(const std::string& text) {
    std::vector<common::Json> events;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (line.find('{') == std::string::npos) {
            continue;
        }
        auto parsed = common::Json::parse(line);
        if (parsed.is_object()) {
            events.push_back(std::move(parsed));
        }
    }
    return events;
}

const common::Json* find_event(const std::vector<common::Json>& events, const std::string& name) {
    for (const common::Json& event : events) {
        if (event.value("event", "") == name) {
            return &event;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("P0-11: 退出码映射：写出/工具=2，其余运行期失败=1", "[cli][exit_code]") {
    using aiaomr::cli::exit_code_for;
    using common::ErrorCode;
    CHECK(exit_code_for(common::make_error(ErrorCode::kWriteFailed, "x")) ==
          aiaomr::cli::kExitCodeWriteOrTool);
    CHECK(exit_code_for(common::make_error(ErrorCode::kToolError, "x")) ==
          aiaomr::cli::kExitCodeWriteOrTool);
    CHECK(exit_code_for(common::make_error(ErrorCode::kInputError, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(exit_code_for(common::make_error(ErrorCode::kProcessingError, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(exit_code_for(common::make_error(ErrorCode::kImageInvalid, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(exit_code_for(common::make_error(ErrorCode::kLowConfidence, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(exit_code_for(common::make_error(ErrorCode::kPurifyFailed, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(exit_code_for(common::make_error(ErrorCode::kSkeletonFailed, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(exit_code_for(common::make_error(ErrorCode::kMeasureFailed, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(exit_code_for(common::make_error(ErrorCode::kConfigError, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(exit_code_for(common::make_error(ErrorCode::kNotImplemented, "x")) ==
          aiaomr::cli::kExitCodeRuntime);
    CHECK(aiaomr::cli::kExitCodeOk == 0);
    CHECK(aiaomr::cli::kExitCodeRuntime == 1);
    CHECK(aiaomr::cli::kExitCodeWriteOrTool == 2);
    CHECK(aiaomr::cli::kExitCodeBadArguments == 3);
}

TEST_CASE("P0-11: CLI11 解析退出码统一映射（106/109 等 → 3，help/version → 0）",
          "[cli][exit_code]") {
    using aiaomr::cli::exit_code_for_cli_parse;
    CHECK(exit_code_for_cli_parse(0) == aiaomr::cli::kExitCodeOk);
    // CLI11 ExitCodes：105 Conversion / 106 Required / 107 Validation / 109 Extras /
    // 113 ArgumentMismatch。
    for (const int cli11_code : {100, 105, 106, 107, 109, 113, 114}) {
        INFO(cli11_code);
        CHECK(exit_code_for_cli_parse(cli11_code) == aiaomr::cli::kExitCodeBadArguments);
    }
}

TEST_CASE("P0-11: 参数错误退出 3，JSON 模式发 run.failed(E_BAD_ARGUMENTS)",
          "[cli][exit_code][events]") {
    using namespace aiaomr::cli;
    int code = -1;
    std::string out;
    std::string err;
    {
        StreamCapture capture;
        code = fail_bad_arguments("--until must be recognition|write", true);
        out = capture.out.str();
        err = capture.err.str();
    }
    CHECK(code == kExitCodeBadArguments);
    const auto events = parse_event_lines(out);
    const common::Json* failed = find_event(events, "run.failed");
    REQUIRE(failed != nullptr);
    CHECK((*failed)["data"]["code"] == kBadArgumentsCode);
    CHECK((*failed)["data"]["message"] == "--until must be recognition|write");
    CHECK(err.find(kBadArgumentsCode) != std::string::npos);
    {
        StreamCapture capture;
        code = fail_bad_arguments("bad args", false);
        out = capture.out.str();
        err = capture.err.str();
    }
    CHECK(code == kExitCodeBadArguments);
    CHECK(out.empty());
    CHECK(err.find("bad args") != std::string::npos);
}

TEST_CASE("P0-11: fail 的退出码与 run.failed 事件 code 一致", "[cli][exit_code][events]") {
    using namespace aiaomr::cli;
    int code = -1;
    std::string out;
    std::string err;
    {
        StreamCapture capture;
        code = fail(common::make_error(common::ErrorCode::kWriteFailed, "write boom"), true);
        out = capture.out.str();
        err = capture.err.str();
    }
    CHECK(code == kExitCodeWriteOrTool);
    const auto events = parse_event_lines(out);
    const common::Json* failed = find_event(events, "run.failed");
    REQUIRE(failed != nullptr);
    CHECK((*failed)["data"]["code"] == "E_WRITE");
    CHECK(err.find("E_WRITE") != std::string::npos);
    {
        StreamCapture capture;
        code = fail(common::make_error(common::ErrorCode::kInputError, "input boom"), false);
        out = capture.out.str();
        err = capture.err.str();
    }
    CHECK(code == kExitCodeRuntime);
    CHECK(out.empty());
    CHECK(err.find("E_INPUT") != std::string::npos);
}

TEST_CASE("P0-10: review.render 只在 --review 路径且实际渲染时汇报", "[cli][events][review]") {
    using aiaomr::cli::review_render_report;
    // --no-review --dump：dump 内部 review 渲染即使产生耗时/页数也不汇报（不写字段、不发事件）。
    CHECK_FALSE(review_render_report(false, 17.748, 1).has_value());
    CHECK_FALSE(review_render_report(false, 0.0, 0).has_value());
    // --review：渲染耗时 > 0 才汇报；耗时 0（如 --until recognition 无 review 产物）不汇报。
    const auto reported = review_render_report(true, 12.5, 2);
    REQUIRE(reported.has_value());
    CHECK((*reported)["total_ms"].get<double>() == 12.5);
    CHECK((*reported)["pages"] == 2);
    CHECK_FALSE(review_render_report(true, 0.0, 0).has_value());
}

TEST_CASE("P0-11: lossy_reasons 统一为 [{code,message}] 数组且空数组也输出",
          "[cli][events][lossy]") {
    using aiaomr::cli::lossy_reasons_json;
    const common::Json empty = lossy_reasons_json({});
    REQUIRE(empty.is_array());
    CHECK(empty.empty());
    const std::vector<writers::LossyReason> reasons{{"empty_measure", "空小节"},
                                                    {"tie_dropped", "tie 断开"}};
    const common::Json array = lossy_reasons_json(reasons);
    REQUIRE(array.is_array());
    REQUIRE(array.size() == 2);
    CHECK(array[0]["code"] == "empty_measure");
    CHECK(array[0]["message"] == "空小节");
    CHECK(array[1]["code"] == "tie_dropped");
    CHECK(array[1]["message"] == "tie 断开");
}

TEST_CASE("cli write: 完整文档 write.done 也输出空 lossy_reasons 数组",
          "[cli][write_command][lossy][events]") {
    const fs::path dir = scratch_dir();
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "complete.gp5";
    {
        std::ofstream file(score_doc, std::ios::binary | std::ios::trunc);
        REQUIRE(file);
        file << common::write_json_string(writers::to_json(complete_document()), true) << "\n";
    }
    std::ostringstream captured;
    std::streambuf* previous = std::cout.rdbuf(captured.rdbuf());
    const int exit_code = aiaomr::cli::write_command(score_doc.string(), out, {}, 1, true, false);
    std::cout.rdbuf(previous);
    CHECK(exit_code == 0);
    const auto events = parse_event_lines(captured.str());
    const common::Json* done = find_event(events, "write.done");
    REQUIRE(done != nullptr);
    CHECK((*done)["data"]["lossy"] == false);
    REQUIRE((*done)["data"].contains("lossy_reasons"));
    CHECK((*done)["data"]["lossy_reasons"].is_array());
    CHECK((*done)["data"]["lossy_reasons"].empty());

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("cli write: strict 完整文档 exit 0", "[cli][write_command][strict]") {
    const fs::path dir = scratch_dir();
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "strict_ok.gp5";
    {
        std::ofstream file(score_doc, std::ios::binary | std::ios::trunc);
        REQUIRE(file);
        file << common::write_json_string(writers::to_json(complete_document()), true) << "\n";
    }
    const int exit_code = aiaomr::cli::write_command(score_doc.string(), out, {}, 1, false, true);
    CHECK(exit_code == 0);
    CHECK(fs::exists(out));

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("cli write stage: writer metadata 透传到 ScoreDocument", "[cli][write_stage]") {
    const fs::path dir = scratch_dir();
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1)};
    writers::WriterMetadata metadata = make_metadata("Song", "Artist", 4);
    metadata.tabber = "Tabber";
    metadata.tempo = 96;
    metadata.tuning = {28, 33, 38, 43};
    metadata.fret_count = 22;
    metadata.clef_transpose = -12;
    const fs::path out = dir / "meta.gp5";

    const auto staged =
        aiaomr::cli::write_score(skeleton, make_measures({1}), metadata, out, false);
    REQUIRE(staged.ok());
    const writers::ScoreHeader& header = staged.value().layout.document.header;
    CHECK(header.title == "Song");
    CHECK(header.artist == "Artist");
    CHECK(header.tabber == "Tabber");
    CHECK(header.tempo == 96);
    CHECK(header.tuning == std::vector<int>{28, 33, 38, 43});
    CHECK(header.fret_count == 22);

    std::error_code error;
    fs::remove_all(dir, error);
}
