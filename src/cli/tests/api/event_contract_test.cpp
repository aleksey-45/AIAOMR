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
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "cli.hpp"
#include "io.hpp"
#include "writers.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "core/timing.hpp"
#include "pipeline/pipeline_stages.hpp"

namespace common = aiaomr::common;
namespace assemble = aiaomr::assemble;
namespace skeleton = aiaomr::skeleton;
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

TEST_CASE("A10: write 子命令只发 write.started/write.done（信封带 schema_version）",
          "[cli][events][write]") {
    using namespace aiaomr::cli;
    ScratchDir dir("cli_event_contract_tmp");
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "complete.gp";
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
    // canonical 完整文档（目标 bass、显式谱号/调号）写出无 warning/lossy，lossy_reasons 仍输出
    // 空数组。
    // warnings 仅在非空时出现（event schema）；canonical 完整文档无 warning。
    CHECK(keys_of(events[1]["data"]) == "bytes,incomplete_beats,lossy,lossy_reasons,measures,out");
    CHECK(events[1]["data"]["lossy"] == false);
    REQUIRE(events[1]["data"]["lossy_reasons"].is_array());
    CHECK(events[1]["data"]["lossy_reasons"].empty());
    CHECK_FALSE(events[1]["data"].contains("warnings"));
    CHECK(events[1]["data"]["bytes"].get<std::uint64_t>() > 0);
    // 文档约定：write 子命令是开发旁路，不发 run.started/run.finished。
    CHECK(find_event(events, "run.started") == nullptr);
    CHECK(find_event(events, "run.finished") == nullptr);
}

TEST_CASE("A10: write.done 在 warning 非空时输出 warnings 数组", "[cli][events][write]") {
    using namespace aiaomr::cli;
    ScratchDir dir("cli_event_contract_warnings_tmp");
    const fs::path score_doc = dir / "score_doc.json";
    const fs::path out = dir / "warnings.gp";
    assemble::ScoreDocument document = complete_document();
    document.navigations.push_back(skeleton::NavigationMark{1, skeleton::NavigationKind::kSegno});
    REQUIRE(write_score_document(score_doc, document));
    std::string captured;
    {
        StreamCapture capture;
        const int code = write_command(score_doc.string(), out, {}, 1, true, false);
        captured = capture.out.str();
        CHECK(code == kExitCodeOk);
    }
    const auto events = parse_event_lines(captured);
    REQUIRE(events.size() == 2);
    REQUIRE(events[1]["data"].contains("warnings"));
    REQUIRE(events[1]["data"]["warnings"].is_array());
    REQUIRE(events[1]["data"]["warnings"].size() == 1);
    CHECK(events[1]["data"]["warnings"][0].get<std::string>().find("导航记号") !=
          std::string::npos);
}

TEST_CASE("A10: write 子命令失败只发 run.failed（E_INPUT 退出 1）", "[cli][events][write]") {
    using namespace aiaomr::cli;
    ScratchDir dir("cli_event_contract_fail_tmp");
    int code = -1;
    std::string captured;
    {
        StreamCapture capture;
        code = write_command((dir / "missing.json").string(), dir / "x.gp", {}, 1, true, false);
        captured = capture.out.str();
    }
    CHECK(code == kExitCodeRuntime);
    CHECK_FALSE(fs::exists(dir / "x.gp"));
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
            record_review_failure(context, "write", "copy", "cannot copy final gp");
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
