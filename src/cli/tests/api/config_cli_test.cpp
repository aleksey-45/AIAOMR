// A6 CLI 配置入口：--config 可重复、缺默认 configs 报 E_CONFIG_ERROR。
#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "cli.hpp"
#include "io.hpp"
#include "core/options.hpp"

namespace {

namespace fs = std::filesystem;
namespace common = aiaomr::common;
using aiaomr::test_support::CwdGuard;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::StreamCapture;
using aiaomr::test_support::write_text;

fs::path repo_configs() {
    return fs::path(AIAOMR_CONFIGS_DIR);
}

struct RunResult {
    int code{0};
    std::string output;
};

RunResult run_json(const std::vector<std::string>& extra_args) {
    std::vector<std::string> args{"aiaomr", "run",     "--out",       "a6_out",      "--class",
                                  "P",      "--until", "recognition", "--no-review", "--json"};
    args.insert(args.end(), extra_args.begin(), extra_args.end());
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    RunResult result;
    {
        StreamCapture capture;
        result.code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
        result.output = capture.out.str() + capture.err.str();
    }
    return result;
}

} // namespace

TEST_CASE("A6 CLI: 缺默认 configs 报 E_CONFIG_ERROR；--config 可重复") {
    const fs::path repo_root = repo_configs().parent_path();
    ScratchDir scratch(repo_root / "build" / "tmp" / "a6_cli_test");

    SECTION("cwd 无 configs/：默认配置缺失 → run.failed E_CONFIG_ERROR，退出 1") {
        CwdGuard cwd(scratch);
        const RunResult result = run_json({"--input", "missing.png"});
        CHECK(result.code == 1);
        CHECK(result.output.find("E_CONFIG_ERROR") != std::string::npos);
        CHECK(result.output.find("required default config") != std::string::npos);
        CHECK(result.output.find("repository root") != std::string::npos);
    }
    SECTION("重复 --config 被接受并深合并；配置合法后继续做输入校验") {
        const fs::path first = scratch / "first.toml";
        const fs::path second = scratch / "second.toml";
        write_text(first, "[skeleton.lines]\nline_spacing_tol = 0.10\n");
        write_text(second, "[skeleton.lines]\ntab_spacing_ratio = 1.30\n");
        CwdGuard cwd(repo_root);
        const RunResult result = run_json(
            {"--input", "missing.png", "--config", first.string(), "--config", second.string()});
        // 配置通过校验（否则会是 E_CONFIG_ERROR）；缺输入按 E_INPUT 退出 1。
        CHECK(result.code == 1);
        CHECK(result.output.find("E_INPUT") != std::string::npos);
        CHECK(result.output.find("E_CONFIG_ERROR") == std::string::npos);
    }
}

TEST_CASE("S31 CLI: 小写 --class 归一化为大写（run.started 事件枚举）") {
    const fs::path repo_root = repo_configs().parent_path();
    ScratchDir scratch(repo_root / "build" / "tmp" / "s31_cli_test");
    CwdGuard cwd(repo_root);
    common::Image image;
    image.width = 32;
    image.height = 32;
    image.channels = 1;
    image.pixels.assign(32 * 32, 245);
    const fs::path input = scratch / "page.png";
    REQUIRE(common::encode_png(image, input).ok());
    std::vector<std::string> args{
        "aiaomr",  "run", "--input", input.string(), "--out",       (scratch / "out").string(),
        "--class", "p",   "--until", "recognition",  "--no-review", "--json"};
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    RunResult result;
    {
        StreamCapture capture;
        result.code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
        result.output = capture.out.str() + capture.err.str();
    }
    CHECK(result.code == 0);
    // 事件里必须是大写枚举（修复前写原始 "p"，流式净化也只认精确 "P"）。
    CHECK(result.output.find("\"class\":\"P\"") != std::string::npos);
    CHECK(result.output.find("\"class\":\"p\"") == std::string::npos);
}

TEST_CASE("--window-systems 只接受 1..16（越界按解析错误退出 3）", "[cli][options][window]") {
    const fs::path repo_root = repo_configs().parent_path();
    ScratchDir scratch(repo_root / "build" / "tmp" / "window_systems_cli_test");
    CwdGuard cwd(repo_root);
    const auto run_with_pages = [&](const std::string& pages) {
        std::vector<std::string> args{"aiaomr",         "run",         "--input",
                                      "missing.png",    "--out",       (scratch / "out").string(),
                                      "--class",        "P",           "--until",
                                      "recognition",    "--no-review", "--json",
                                      "--window-systems", pages};
        std::vector<char*> argv;
        argv.reserve(args.size());
        for (std::string& arg : args) {
            argv.push_back(arg.data());
        }
        RunResult result;
        {
            StreamCapture capture;
            result.code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
            result.output = capture.out.str() + capture.err.str();
        }
        return result;
    };
    for (const char* bad : {"0", "17", "-1"}) {
        INFO("--window-systems " << bad);
        const RunResult result = run_with_pages(bad);
        CHECK(result.code == 3);
        CHECK_FALSE(fs::exists(scratch / "out"));
    }
    for (const char* good : {"1", "8", "16"}) {
        INFO("--window-systems " << good);
        const RunResult result = run_with_pages(good);
        // 解析通过后进入 run：缺输入按 E_INPUT 退出 1（不是参数错误 3）。
        CHECK(result.code == 1);
        CHECK(result.output.find("E_INPUT") != std::string::npos);
    }
}

TEST_CASE("--window-pages 已移除（不保留旧语义别名，未知选项退出 3）",
          "[cli][options][window]") {
    const fs::path repo_root = repo_configs().parent_path();
    ScratchDir scratch(repo_root / "build" / "tmp" / "window_old_flag_cli_test");
    CwdGuard cwd(repo_root);
    std::vector<std::string> args{"aiaomr",         "run",         "--input",
                                  "missing.png",    "--out",       (scratch / "out").string(),
                                  "--class",        "P",           "--until",
                                  "recognition",    "--no-review", "--json",
                                  "--window-pages", "2"};
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    RunResult result;
    {
        StreamCapture capture;
        result.code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
        result.output = capture.out.str() + capture.err.str();
    }
    CHECK(result.code == 3);
    CHECK_FALSE(fs::exists(scratch / "out"));
}
