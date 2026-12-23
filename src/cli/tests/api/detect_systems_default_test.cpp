// A1 切默认：detect_systems 默认开启的 CLI 端到端证据（合成页，非真实语料）。
// 不传 --detect-systems 也产出 systems.json/systems；显式 --detect-systems 兼容且输出一致；
// --restack 正常重排并落原页。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "cli.hpp"
#include "io.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "image.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;

using aiaomr::test_support::CwdGuard;
using aiaomr::test_support::find_event;
using aiaomr::test_support::parse_event_lines;
using aiaomr::test_support::read_text;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::StreamCapture;
using aiaomr::test_support::write_text;

namespace {

// 与 purify 系统行单测同构：400×500，staff 5 线（60..140，线距 20）、TAB 4 线（230..320，
// 弦距 30 = 1.5×20）；P 归一化测到 deg=20，处于 [20,30] 内不缩放，--rows staff,tab 严格配对。
constexpr int kPageWidth = 400;
constexpr int kPageHeight = 500;
constexpr uint8_t kInk = 30;

common::Image make_score_page() {
    common::Image image = aiaomr::test_support::blank_rgb(kPageWidth, kPageHeight);
    for (int line = 0; line < 5; ++line) {
        aiaomr::test_support::paint_line(image, 60 + line * 20, kInk, 2);
    }
    for (int line = 0; line < 4; ++line) {
        aiaomr::test_support::paint_line(image, 230 + line * 30, kInk, 2);
    }
    return image;
}

// 走真实 run_cli 入口：--class P 跳过 AI、--rows staff,tab 声明行结构、--until purify 早退。
// CLI 从 cwd 的 configs/ 读默认 TOML（缺文件即 E_CONFIG_ERROR）；ctest 的 cwd 在构建目录，
// 所以显式切到仓库根（AIAOMR_CONFIGS_DIR 的父目录），测试结束由 CwdGuard 恢复。
int run_purify(const fs::path& input_png, const fs::path& out, const std::string& dump_level,
               const std::vector<std::string>& extra_args, std::string* stdout_text) {
    CwdGuard cwd(fs::path(AIAOMR_CONFIGS_DIR).parent_path());
    std::vector<std::string> args{"aiaomr",       "run",        "--input", input_png.string(),
                                  "--out",        out.string(), "--class", "P",
                                  "--rows",       "staff,tab",  "--until", "purify",
                                  "--no-review",  "--json",     "--dump",  (out / "dump").string(),
                                  "--dump-level", dump_level};
    args.insert(args.end(), extra_args.begin(), extra_args.end());
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    int code = 0;
    {
        StreamCapture capture;
        code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
        *stdout_text = capture.out.str();
    }
    return code;
}

int run_raw(const std::vector<std::string>& extra_args, std::string* stdout_text) {
    CwdGuard cwd(fs::path(AIAOMR_CONFIGS_DIR).parent_path());
    std::vector<std::string> args{"aiaomr", "run"};
    args.insert(args.end(), extra_args.begin(), extra_args.end());
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    int code = 0;
    {
        StreamCapture capture;
        code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
        *stdout_text = capture.out.str();
    }
    return code;
}

} // namespace

TEST_CASE("A1 CLI: 默认/兼容 flag/restack 三种调用都产出 purify systems", "[cli][purify][system]") {
    ScratchDir dir("cli_detect_systems_tmp");
    const fs::path input_png = dir / "page.png";
    REQUIRE(common::encode_png(make_score_page(), input_png).ok());

    // (1) 不传 --detect-systems：默认路径必须写 systems.json，事件正常收尾。
    std::string default_stdout;
    const fs::path default_out = dir / "default";
    const int default_code = run_purify(input_png, default_out, "json", {}, &default_stdout);
    INFO("default stdout: " << default_stdout);
    REQUIRE(default_code == 0);
    const fs::path default_systems = default_out / "dump" / "purify" / "systems.json";
    REQUIRE(fs::is_regular_file(default_systems));
    CHECK(default_stdout.find("purify.done") != std::string::npos);
    CHECK(default_stdout.find("run.finished") != std::string::npos);

    const auto parsed = common::parse_json_file(default_systems);
    REQUIRE(parsed.ok());
    const common::Json& systems_json = parsed.value();
    CHECK(systems_json["schema_version"] == 1);
    REQUIRE(systems_json["pages"].size() == 1);
    const common::Json& page = systems_json["pages"][0];
    CHECK(page["restacked"] == false);
    REQUIRE(page["systems"].size() == 1);
    const common::Json& system = page["systems"][0];
    CHECK(system["index"] == 1);
    CHECK(system["deg"].get<double>() == Catch::Approx(20.0));
    REQUIRE(system["rows"].size() == 2);
    CHECK(system["rows"][0]["kind"] == "staff");
    CHECK(system["rows"][0]["lines"].size() == 5);
    CHECK(system["rows"][1]["kind"] == "tab");
    CHECK(system["rows"][1]["lines"].size() == 4);
    CHECK(system["missing_rows"].empty());

    // (2) --detect-systems 仍被接受（兼容 no-op），且与默认路径产物逐字节一致。
    std::string explicit_stdout;
    const fs::path explicit_out = dir / "explicit";
    const int explicit_code =
        run_purify(input_png, explicit_out, "json", {"--detect-systems"}, &explicit_stdout);
    INFO("explicit stdout: " << explicit_stdout);
    REQUIRE(explicit_code == 0);
    const fs::path explicit_systems = explicit_out / "dump" / "purify" / "systems.json";
    REQUIRE(fs::is_regular_file(explicit_systems));
    CHECK(read_text(explicit_systems) == read_text(default_systems));

    // (3) --restack 正常：页面重排标记 + systems + 重排前原页落盘（full dump）。
    std::string restack_stdout;
    const fs::path restack_out = dir / "restack";
    const int restack_code =
        run_purify(input_png, restack_out, "full", {"--restack"}, &restack_stdout);
    INFO("restack stdout: " << restack_stdout);
    REQUIRE(restack_code == 0);
    const fs::path restack_systems = restack_out / "dump" / "purify" / "systems.json";
    REQUIRE(fs::is_regular_file(restack_systems));
    const auto restacked = common::parse_json_file(restack_systems);
    REQUIRE(restacked.ok());
    REQUIRE(restacked.value()["pages"].size() == 1);
    CHECK(restacked.value()["pages"][0]["restacked"] == true);
    REQUIRE(restacked.value()["pages"][0]["systems"].size() == 1);
    CHECK(fs::is_regular_file(restack_out / "dump" / "purify" / "page_001.original.png"));
    CHECK(fs::is_regular_file(restack_out / "dump" / "purify" / "page_001.purified.png"));
}

TEST_CASE(
    "T11 CLI: --rows overrides stub AI rows and recognition.done/dump carry effective RowPlan",
    "[cli][recognition][row_plan]") {
    ScratchDir dir("cli_row_plan_override_tmp");
    const fs::path input_png = dir / "page.png";
    REQUIRE(common::encode_png(make_score_page(), input_png).ok());
    const fs::path stub = dir / "stub.json";
    REQUIRE(write_text(
        stub,
        R"({"class":"P","instrument":"bass","systems":[["staff","tab"],["staff","staff","tab"]]})"));
    const fs::path out = dir / "out";
    std::string stdout_text;
    const int code =
        run_raw({"--input", input_png.string(), "--out", out.string(), "--provider", "stub",
                 "--stub-path", stub.string(), "--rows", "~staff:vocal,staff:bass,tab", "--until",
                 "recognition", "--dump", "--dump-level", "json", "--no-review", "--json"},
                &stdout_text);
    INFO("stdout: " << stdout_text);
    REQUIRE(code == 0);
    const std::vector<common::Json> events = parse_event_lines(stdout_text);
    const common::Json* done = find_event(events, "recognition.done");
    REQUIRE(done != nullptr);
    CHECK((*done)["data"]["rows"] == common::Json::array({"staff", "staff", "tab"}));
    const common::Json& row_plan = (*done)["data"]["row_plan"];
    REQUIRE(row_plan["patterns"].size() == 1);
    REQUIRE(row_plan["patterns"][0]["rows"].size() == 3);
    CHECK(row_plan["patterns"][0]["rows"][0]["kind"] == "staff");
    CHECK(row_plan["patterns"][0]["rows"][0]["instrument"] == "vocal");
    CHECK(row_plan["patterns"][0]["rows"][0]["disposition"] == "drop");
    CHECK(row_plan["patterns"][0]["rows"][1]["instrument"] == "bass");
    CHECK(row_plan["patterns"][0]["rows"][1]["disposition"] == "keep");
    CHECK(row_plan["patterns"][0]["rows"][2]["kind"] == "tab");

    const fs::path profile_path = out / "dump" / "recognition" / "page_001.profile.json";
    const auto profile = common::parse_json_file(profile_path);
    REQUIRE(profile.ok());
    CHECK(profile.value()["class"] == "P");
    CHECK(profile.value()["row_plan"] == row_plan);
    CHECK(profile.value()["rows"] == (*done)["data"]["rows"]);
}

TEST_CASE("T11 CLI: without --rows the recognition per-system plan is the effective RowPlan",
          "[cli][recognition][row_plan]") {
    ScratchDir dir("cli_row_plan_observation_tmp");
    const fs::path input_png = dir / "page.png";
    REQUIRE(common::encode_png(make_score_page(), input_png).ok());
    const fs::path stub = dir / "stub.json";
    REQUIRE(write_text(
        stub,
        R"({"class":"P","instrument":"bass","systems":[["staff","tab"],["staff","staff","tab"]]})"));
    const fs::path out = dir / "out";
    std::string stdout_text;
    const int code =
        run_raw({"--input", input_png.string(), "--out", out.string(), "--provider", "stub",
                 "--stub-path", stub.string(), "--until", "recognition", "--no-review", "--json"},
                &stdout_text);
    INFO("stdout: " << stdout_text);
    REQUIRE(code == 0);
    const std::vector<common::Json> events = parse_event_lines(stdout_text);
    const common::Json* done = find_event(events, "recognition.done");
    REQUIRE(done != nullptr);
    const common::Json& row_plan = (*done)["data"]["row_plan"];
    REQUIRE(row_plan["patterns"].size() == 2);
    REQUIRE(row_plan["patterns"][0]["rows"].size() == 2);
    REQUIRE(row_plan["patterns"][1]["rows"].size() == 3);
    CHECK(row_plan["patterns"][0]["rows"][0]["instrument"] == "unknown");
    CHECK_FALSE(row_plan["patterns"][0].contains("binding"));
    // 旧 flat rows = 首个 pattern 的兼容投影。
    CHECK((*done)["data"]["rows"] == common::Json::array({"staff", "tab"}));
}

TEST_CASE("T11 CLI: legacy --rows staff,tab,number and --write-tracks ids are accepted",
          "[cli][recognition][row_plan][write_tracks]") {
    ScratchDir dir("cli_row_plan_legacy_tmp");
    const fs::path input_png = dir / "page.png";
    REQUIRE(common::encode_png(make_score_page(), input_png).ok());

    std::string stdout_text;
    int code =
        run_raw({"--input", input_png.string(), "--out", (dir / "legacy").string(), "--class", "P",
                 "--rows", "staff,tab,number", "--until", "recognition", "--no-review", "--json"},
                &stdout_text);
    INFO("stdout: " << stdout_text);
    REQUIRE(code == 0);
    const std::vector<common::Json> events = parse_event_lines(stdout_text);
    const common::Json* done = find_event(events, "recognition.done");
    REQUIRE(done != nullptr);
    CHECK((*done)["data"]["rows"] == common::Json::array({"staff", "tab", "number"}));
    REQUIRE((*done)["data"]["row_plan"]["patterns"].size() == 1);
    CHECK((*done)["data"]["row_plan"]["patterns"][0]["rows"].size() == 3);

    code = run_raw({"--input", input_png.string(), "--out", (dir / "tracks").string(), "--class",
                    "P", "--rows", "staff:bass,tab", "--write-tracks", "bass,lead", "--until",
                    "recognition", "--no-review", "--json"},
                   &stdout_text);
    INFO("stdout: " << stdout_text);
    CHECK(code == 0);
}

TEST_CASE("T11 CLI: malformed --rows/--write-tracks are argument errors (exit 3, run.failed)",
          "[cli][recognition][row_plan][write_tracks]") {
    ScratchDir dir("cli_row_plan_errors_tmp");
    const fs::path input_png = dir / "page.png";
    REQUIRE(common::encode_png(make_score_page(), input_png).ok());

    const auto expect_bad = [&](const std::vector<std::string>& extra, const char* needle) {
        std::string stdout_text;
        const int code = run_raw(extra, &stdout_text);
        INFO("stdout: " << stdout_text);
        CHECK(code == aiaomr::cli::kExitCodeBadArguments);
        const std::vector<common::Json> events = parse_event_lines(stdout_text);
        REQUIRE(events.size() == 1);
        CHECK(events[0]["event"] == "run.failed");
        CHECK(events[0]["data"]["code"] == "E_BAD_ARGUMENTS");
        CHECK(std::string(events[0]["data"]["message"].get<std::string>()).find(needle) !=
              std::string::npos);
    };
    expect_bad({"--input", input_png.string(), "--out", (dir / "bad_rows").string(), "--rows",
                "staff:sax", "--json", "--no-review"},
               "invalid --rows");
    expect_bad({"--input", input_png.string(), "--out", (dir / "bad_tracks").string(), "--rows",
                "staff:bass,tab", "--write-tracks", "bass,,vocal", "--json", "--no-review"},
               "invalid --write-tracks");
    expect_bad({"--input", input_png.string(), "--out", (dir / "empty_rows").string(), "--rows", "",
                "--json", "--no-review"},
               "must not be empty");
}
