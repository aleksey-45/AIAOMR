// A6 CLI 配置入口：--config 可重复、缺默认 configs 报 E_CONFIG_ERROR、help 与默认值同步。
#include "catch_amalgamated.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "cli.hpp"
#include "io.hpp"
#include "core/config.hpp"
#include "core/options.hpp"

namespace {

namespace fs = std::filesystem;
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

std::string run_help() {
    std::vector<std::string> args{"aiaomr", "run", "--help"};
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    StreamCapture capture;
    const int code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
    CHECK(code == 0);
    return capture.out.str();
}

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

TEST_CASE("A6 CLI: --config 说明与 max-side 默认 help 同步") {
    const std::string help = run_help();
    CHECK(help.find("--config") != std::string::npos);
    CHECK(help.find("repeatable") != std::string::npos);
    CHECK(help.find("deep-merged") != std::string::npos);
    CHECK(help.find("repository root") != std::string::npos);
    CHECK(help.find("P 8192, V/S 5120") != std::string::npos);
    CHECK(help.find("V/S 4096") == std::string::npos);
    const aiaomr::cli::RunOptions defaults;
    CHECK(defaults.configs.empty());
}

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
