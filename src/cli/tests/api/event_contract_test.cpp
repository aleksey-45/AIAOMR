// A10：CLI 事件契约（信封 schema_version、run.finished 收尾、write.done 同源摘要、退出码表）。
// 只钉稳定字段集合与类型，不钉 duration_ms/timings_ms 等易变数值。
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "cli.hpp"
#include "io.hpp"
#include "writers.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "core/timing.hpp"
#include "pipeline/pipeline_stages.hpp"

namespace common = aiaomr::common;
namespace writers = aiaomr::writers;
namespace fs = std::filesystem;

using aiaomr::test_support::complete_document;
using aiaomr::test_support::find_event;
using aiaomr::test_support::parse_event_lines;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::StreamCapture;
using aiaomr::test_support::write_score_document;

namespace {

// 对象键集合的稳定文本形式（升序、逗号分隔）；用于钉字段集合而不依赖 JSON 键序。
std::string keys_of(const common::Json& object) {
    if (!object.is_object()) {
        return "<not-an-object>";
    }
    std::vector<std::string> names;
    for (auto it = object.begin(); it != object.end(); ++it) {
        names.push_back(it.key());
    }
    std::sort(names.begin(), names.end());
    std::string joined;
    for (const std::string& name : names) {
        if (!joined.empty()) {
            joined += ",";
        }
        joined += name;
    }
    return joined;
}

} // namespace

TEST_CASE("A10: emit_event 信封固定为 event/schema_version/data 且一行一条",
          "[cli][events][schema]") {
    using aiaomr::cli::emit_event;
    using aiaomr::cli::kEventSchemaVersion;
    std::string out;
    {
        StreamCapture capture;
        emit_event(true, "demo.event", common::Json{{"k", 1}});
        out = capture.out.str();
    }
    CHECK(kEventSchemaVersion == 1);
    const auto events = parse_event_lines(out);
    REQUIRE(events.size() == 1);
    const common::Json& event = events.front();
    CHECK(keys_of(event) == "data,event,schema_version");
    CHECK(event["event"] == "demo.event");
    CHECK(event["schema_version"] == kEventSchemaVersion);
    CHECK(event["schema_version"] == 1);
    CHECK(event["data"]["k"] == 1);
    // 一行一个事件：单条事件只有一个结尾换行（字段内换行由 JSON 转义）。
    CHECK(std::count(out.begin(), out.end(), '\n') == 1);
    // 非 --json 模式不发事件。
    {
        StreamCapture capture;
        emit_event(false, "demo.event", common::Json{{"k", 1}});
        out = capture.out.str();
    }
    CHECK(out.empty());
}

TEST_CASE("A10: run.failed 走同一信封并带 code/message", "[cli][events][schema][exit_code]") {
    using namespace aiaomr::cli;
    int code = -1;
    std::string out;
    {
        StreamCapture capture;
        code = fail(common::make_error(common::ErrorCode::kWriteFailed, "write boom"), true);
        out = capture.out.str();
    }
    CHECK(code == kExitCodeWriteOrTool);
    auto events = parse_event_lines(out);
    REQUIRE(events.size() == 1);
    CHECK(events[0]["event"] == "run.failed");
    CHECK(events[0]["schema_version"] == kEventSchemaVersion);
    CHECK(keys_of(events[0]) == "data,event,schema_version");
    CHECK(keys_of(events[0]["data"]) == "code,message");
    CHECK(events[0]["data"]["code"] == "E_WRITE");
    CHECK(events[0]["data"]["message"] == "write boom");

    {
        StreamCapture capture;
        code = fail_bad_arguments("bad args", true);
        out = capture.out.str();
    }
    CHECK(code == kExitCodeBadArguments);
    events = parse_event_lines(out);
    REQUIRE(events.size() == 1);
    CHECK(events[0]["event"] == "run.failed");
    CHECK(events[0]["schema_version"] == kEventSchemaVersion);
    CHECK(events[0]["data"]["code"] == kBadArgumentsCode);
    CHECK(events[0]["data"]["message"] == "bad args");
}

TEST_CASE("A10: write_result_json 是 write.done/run.finished 的同源摘要", "[cli][events][write]") {
    using aiaomr::cli::write_result_json;
    writers::WriteResult result;
    result.output_path = "out/song.gp5";
    result.bytes = 123;
    result.measures = 4;
    result.incomplete_beats = 1;
    result.lossy = true;
    result.lossy_reasons = {{"empty_measure", "空小节"}, {"tie_dropped", "tie 断开"}};

    const common::Json minimal = write_result_json(result);
    CHECK(keys_of(minimal) == "bytes,incomplete_beats,lossy,lossy_reasons,measures,out");
    CHECK(minimal["out"] == "out/song.gp5");
    CHECK(minimal["bytes"] == 123);
    CHECK(minimal["measures"] == 4);
    CHECK(minimal["incomplete_beats"] == 1);
    CHECK(minimal["lossy"] == true);
    REQUIRE(minimal["lossy_reasons"].is_array());
    REQUIRE(minimal["lossy_reasons"].size() == 2);
    CHECK(keys_of(minimal["lossy_reasons"][0]) == "code,message");
    CHECK(minimal["lossy_reasons"][0]["code"] == "empty_measure");
    CHECK(minimal["lossy_reasons"][1]["code"] == "tie_dropped");
    CHECK_FALSE(minimal.contains("warnings"));
    CHECK_FALSE(minimal.contains("repeat"));

    result.warnings = {"w1", "w2"};
    const common::Json full = write_result_json(result, 3);
    CHECK(keys_of(full) ==
          "bytes,incomplete_beats,lossy,lossy_reasons,measures,out,repeat,warnings");
    CHECK(full["repeat"] == 3);
    CHECK(full["warnings"] == common::Json::array({"w1", "w2"}));
    CHECK_FALSE(write_result_json(result, 1).contains("repeat"));

    writers::WriteResult clean;
    clean.output_path = "out/clean.gp5";
    clean.lossy = false;
    const common::Json clean_json = write_result_json(clean);
    CHECK(clean_json["lossy"] == false);
    REQUIRE(clean_json["lossy_reasons"].is_array());
    CHECK(clean_json["lossy_reasons"].empty());
    CHECK_FALSE(clean_json.contains("warnings"));
}

TEST_CASE("A10: write 子命令只发 write.started/write.done（信封带 schema_version）",
          "[cli][events][write]") {
    using namespace aiaomr::cli;
    ScratchDir dir("cli_event_contract_tmp");
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "complete.gp5";
    REQUIRE(write_score_document(score_doc, complete_document()));
    int code = -1;
    std::string captured;
    {
        StreamCapture capture;
        code = write_command(score_doc.string(), out, {}, 1, true, false);
        captured = capture.out.str();
    }
    CHECK(code == kExitCodeOk);
    CHECK(fs::exists(out));
    const auto events = parse_event_lines(captured);
    REQUIRE(events.size() == 2);
    CHECK(events[0]["event"] == "write.started");
    CHECK(events[1]["event"] == "write.done");
    for (const common::Json& event : events) {
        CHECK(event["schema_version"] == kEventSchemaVersion);
        CHECK(keys_of(event) == "data,event,schema_version");
    }
    CHECK(keys_of(events[0]["data"]) == "out,score_doc,strict");
    CHECK(events[0]["data"]["strict"] == false);
    CHECK(events[0]["data"]["score_doc"] == score_doc.string());
    // 完整文档：无 warnings、无 repeat，lossy_reasons 仍输出空数组。
    CHECK(keys_of(events[1]["data"]) == "bytes,incomplete_beats,lossy,lossy_reasons,measures,out");
    CHECK(events[1]["data"]["lossy"] == false);
    REQUIRE(events[1]["data"]["lossy_reasons"].is_array());
    CHECK(events[1]["data"]["lossy_reasons"].empty());
    CHECK(events[1]["data"]["bytes"].get<std::uint64_t>() > 0);
    // 文档约定：write 子命令是开发旁路，不发 run.started/run.finished。
    CHECK(find_event(events, "run.started") == nullptr);
    CHECK(find_event(events, "run.finished") == nullptr);
}

TEST_CASE("A10: write 子命令失败只发 run.failed（E_INPUT 退出 1）", "[cli][events][write]") {
    using namespace aiaomr::cli;
    ScratchDir dir("cli_event_contract_fail_tmp");
    int code = -1;
    std::string captured;
    {
        StreamCapture capture;
        code = write_command((dir / "missing.json").string(), dir / "x.gp5", {}, 1, true, false);
        captured = capture.out.str();
    }
    CHECK(code == kExitCodeRuntime);
    CHECK_FALSE(fs::exists(dir / "x.gp5"));
    const auto events = parse_event_lines(captured);
    REQUIRE(events.size() == 1);
    CHECK(events[0]["event"] == "run.failed");
    CHECK(events[0]["schema_version"] == kEventSchemaVersion);
    CHECK(keys_of(events[0]["data"]) == "code,message");
    CHECK(events[0]["data"]["code"] == "E_INPUT");
    CHECK(find_event(events, "write.done") == nullptr);
}

TEST_CASE("A10: run.finished 公共字段与 review 事件同源", "[cli][events][review]") {
    using namespace aiaomr::cli;
    RunOptions run;
    run.json = true;
    run.review = false;
    run.until = "measure";
    run.review_group = "single";
    const common::Json config = common::Json::object();

    SECTION("无 review：只发 run.finished，含 timings_ms 与空 review_errors") {
        StageTimings timings;
        PipelineContext context(run, config, common::Json::object(), timings,
                                std::chrono::steady_clock::now());
        int code = -1;
        std::string out;
        {
            StreamCapture capture;
            code = finish_event(context, common::Json{{"song", "s"}, {"until", "measure"}});
            out = capture.out.str();
        }
        CHECK(code == kExitCodeOk);
        const auto events = parse_event_lines(out);
        REQUIRE(events.size() == 1);
        const common::Json& finished = events[0];
        CHECK(finished["event"] == "run.finished");
        CHECK(finished["schema_version"] == kEventSchemaVersion);
        CHECK(keys_of(finished["data"]) == "review_errors,song,timings_ms,until");
        CHECK(finished["data"]["song"] == "s");
        CHECK(finished["data"]["until"] == "measure");
        REQUIRE(finished["data"]["timings_ms"].is_object());
        CHECK(finished["data"]["timings_ms"]["total"].is_number());
        REQUIRE(finished["data"]["review_errors"].is_array());
        CHECK(finished["data"]["review_errors"].empty());
        CHECK(find_event(events, "review.render") == nullptr);
    }

    SECTION("--review 实际渲染：review.render 先发，run.finished 带同源 review_render_*") {
        RunOptions reviewed = run;
        reviewed.review = true;
        StageTimings timings;
        PipelineContext context(reviewed, config, common::Json::object(), timings,
                                std::chrono::steady_clock::now());
        context.review_stats.total_ms = 12.5;
        context.review_stats.pages = 2;
        int code = -1;
        std::string out;
        {
            StreamCapture capture;
            code = finish_event(context, common::Json{{"song", "s"}, {"until", "measure"}});
            out = capture.out.str();
        }
        CHECK(code == kExitCodeOk);
        const auto events = parse_event_lines(out);
        REQUIRE(events.size() == 2);
        CHECK(events[0]["event"] == "review.render");
        CHECK(events[0]["schema_version"] == kEventSchemaVersion);
        CHECK(keys_of(events[0]["data"]) == "pages,total_ms");
        CHECK(events[0]["data"]["total_ms"] == 12.5);
        CHECK(events[0]["data"]["pages"] == 2);
        const common::Json& finished = events[1];
        CHECK(finished["event"] == "run.finished");
        CHECK(finished["schema_version"] == kEventSchemaVersion);
        CHECK(keys_of(finished["data"]) ==
              "review_errors,review_render_ms,review_render_pages,song,timings_ms,until");
        CHECK(finished["data"]["review_render_ms"] == 12.5);
        CHECK(finished["data"]["review_render_pages"] == 2);
    }

    SECTION("review 失败：review.write_failed 逐条 + review_errors + 退出码 2") {
        RunOptions reviewed = run;
        reviewed.review = true;
        StageTimings timings;
        PipelineContext context(reviewed, config, common::Json::object(), timings,
                                std::chrono::steady_clock::now());
        int code = -1;
        std::string out;
        {
            StreamCapture capture;
            record_review_failure(context, "measure", "write", "cannot write review png");
            record_review_failure(context, "write", "copy", "cannot copy final gp5");
            code = finish_event(context, common::Json{{"song", "s"}});
            out = capture.out.str();
        }
        CHECK(code == kExitCodeWriteOrTool);
        const auto events = parse_event_lines(out);
        REQUIRE(events.size() == 3);
        for (std::size_t index = 0; index < 2; ++index) {
            CHECK(events[index]["event"] == "review.write_failed");
            CHECK(events[index]["schema_version"] == kEventSchemaVersion);
            CHECK(keys_of(events[index]["data"]) == "message,operation,stage");
        }
        const common::Json& finished = events[2];
        CHECK(finished["event"] == "run.finished");
        const auto& errors = finished["data"]["review_errors"];
        REQUIRE(errors.is_array());
        REQUIRE(errors.size() == 2);
        CHECK(keys_of(errors[0]) == "message,operation,stage");
        CHECK(errors[0]["stage"] == "measure");
        CHECK(errors[0]["operation"] == "write");
        CHECK(errors[1]["stage"] == "write");
        CHECK(errors[1]["operation"] == "copy");
    }
}

TEST_CASE("A10: 退出码表 0/1/2/3 与错误码映射", "[cli][exit_code]") {
    using common::ErrorCode;
    using namespace aiaomr::cli;
    CHECK(kExitCodeOk == 0);
    CHECK(kExitCodeRuntime == 1);
    CHECK(kExitCodeWriteOrTool == 2);
    CHECK(kExitCodeBadArguments == 3);
    // 运行期错误：写出/工具失败为 2，其余输入/处理/配置错误为 1。
    const std::pair<ErrorCode, int> table[] = {
        {ErrorCode::kInputError, kExitCodeRuntime},
        {ErrorCode::kProcessingError, kExitCodeRuntime},
        {ErrorCode::kImageInvalid, kExitCodeRuntime},
        {ErrorCode::kVlmUnavailable, kExitCodeRuntime},
        {ErrorCode::kVlmSchema, kExitCodeRuntime},
        {ErrorCode::kLowConfidence, kExitCodeRuntime},
        {ErrorCode::kPurifyFailed, kExitCodeRuntime},
        {ErrorCode::kSkeletonFailed, kExitCodeRuntime},
        {ErrorCode::kMeasureFailed, kExitCodeRuntime},
        {ErrorCode::kConfigError, kExitCodeRuntime},
        {ErrorCode::kToolError, kExitCodeWriteOrTool},
        {ErrorCode::kWriteFailed, kExitCodeWriteOrTool},
    };
    for (const auto& [error_code, expected] : table) {
        INFO(common::error_code_name(error_code));
        CHECK(exit_code_for(common::make_error(error_code, "x")) == expected);
    }
    // CLI11 解析错误：help/version(0) 保持 0，其余（缺必填/未知选项/转换失败等）统一 3。
    CHECK(exit_code_for_cli_parse(0) == kExitCodeOk);
    for (const int cli11_code : {100, 105, 106, 107, 109, 113, 114}) {
        INFO(cli11_code);
        CHECK(exit_code_for_cli_parse(cli11_code) == kExitCodeBadArguments);
    }
}
