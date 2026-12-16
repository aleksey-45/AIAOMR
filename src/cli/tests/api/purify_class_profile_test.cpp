// A3：P/V/S 类画像回 purify（resolve_for_class）；CLI 只传 class/显式 flag；显式 --config 优先。
#include "catch_amalgamated.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "core/config.hpp"
#include "core/options.hpp"
#include "image.hpp"
#include "pipeline/pipeline_stages.hpp"

namespace {

namespace common = aiaomr::common;
namespace cli = aiaomr::cli;
namespace purify = aiaomr::purify;
namespace fs = std::filesystem;
using aiaomr::recognition::InputClass;

fs::path repo_configs() {
    return fs::path(AIAOMR_CONFIGS_DIR);
}

common::Result<purify::PurifyOptions> prepare(const cli::RunOptions& run,
                                              const common::Json& config,
                                              const common::Json& explicit_config, InputClass cls) {
    cli::StageTimings timings;
    cli::PipelineContext context(run, config, explicit_config, timings,
                                 std::chrono::steady_clock::now());
    return cli::prepare_purify_options(context, cls);
}

class TempDir {
  public:
    TempDir() {
        std::error_code ignored;
        path_ = fs::path(AIAOMR_CONFIGS_DIR).parent_path() / "build" / "tmp" / "a3_class_profile";
        fs::remove_all(path_, ignored);
        fs::create_directories(path_, ignored);
    }
    ~TempDir() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const fs::path& path() const {
        return path_;
    }

  private:
    fs::path path_;
};

fs::path write_text(const fs::path& dir, const std::string& name, const std::string& text) {
    const fs::path path = dir / name;
    std::ofstream file(path, std::ios::binary);
    file << text;
    file.close();
    return path;
}

class CwdGuard {
  public:
    explicit CwdGuard(const fs::path& next) : old_(fs::current_path()) {
        std::error_code ignored;
        fs::current_path(next, ignored);
    }
    ~CwdGuard() {
        std::error_code ignored;
        fs::current_path(old_, ignored);
    }
    CwdGuard(const CwdGuard&) = delete;
    CwdGuard& operator=(const CwdGuard&) = delete;

  private:
    fs::path old_;
};

std::string read_text(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

struct RunResult {
    int code{0};
    std::string text;
};

// 真实 run_cli：--class P 跳过 AI、--until purify 早退；--dump 写出 page_001.purified.png。
RunResult run_purify(const fs::path& input_png, const fs::path& out,
                     const std::vector<std::string>& extra_args) {
    std::vector<std::string> args{"aiaomr",      "run",
                                  "--input",     input_png.string(),
                                  "--out",       out.string(),
                                  "--class",     "P",
                                  "--until",     "purify",
                                  "--no-review", "--json",
                                  "--dump",      (out / "dump").string()};
    args.insert(args.end(), extra_args.begin(), extra_args.end());
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    std::ostringstream out_stream;
    std::ostringstream err_stream;
    std::streambuf* old_out = std::cout.rdbuf(out_stream.rdbuf());
    std::streambuf* old_err = std::cerr.rdbuf(err_stream.rdbuf());
    RunResult result;
    result.code = cli::run_cli(static_cast<int>(argv.size()), argv.data());
    std::cout.rdbuf(old_out);
    std::cerr.rdbuf(old_err);
    result.text = out_stream.str() + err_stream.str();
    return result;
}

} // namespace

TEST_CASE("A3 CLI: P/V/S 类画像默认值（表驱动）", "[cli][purify][class-profile]") {
    auto merged = cli::load_merged_config_from(repo_configs(), {});
    REQUIRE(merged.ok());
    const common::Json no_overrides = common::Json::object();
    const cli::RunOptions defaults;

    struct Row {
        InputClass cls;
        const char* name;
        bool enable_denoise;
        double min_deskew_deg;
        int side;
        bool video_stitch;
    };
    const Row rows[] = {
        {InputClass::kP, "P", false, 2.0, 8192, false},
        {InputClass::kV, "V", true, 0.5, 5120, true},
        {InputClass::kS, "S", true, 0.5, 5120, false},
    };
    for (const Row& row : rows) {
        INFO(row.name);
        const auto options = prepare(defaults, merged.value(), no_overrides, row.cls);
        REQUIRE(options.ok());
        CHECK(options.value().enable_denoise == row.enable_denoise);
        CHECK(options.value().min_deskew_deg == Catch::Approx(row.min_deskew_deg));
        CHECK(options.value().input_max_side_px == row.side);
        CHECK(options.value().page_max_side_px == row.side);
        CHECK(options.value().stitch_gaps == row.video_stitch);
        CHECK(options.value().clean_video_ui == row.video_stitch);
        CHECK(options.value().system_stitch == row.video_stitch);
        CHECK(options.value().stitch_domain == purify::StitchDomain::kOrderedSequence);
        CHECK(options.value().detect_systems);
        CHECK_FALSE(options.value().restack);
        CHECK_FALSE(options.value().keep_page_mask);
    }
}

TEST_CASE("A3 CLI: --config 显式键优先于类画像", "[cli][purify][class-profile]") {
    TempDir temp;
    const fs::path cfg_a = write_text(
        temp.path(), "cfg_a.toml",
        "[purify.clean]\nenable_denoise = true\n[purify.deskew]\nmin_deskew_deg = 0.5\n");
    const fs::path cfg_b = write_text(
        temp.path(), "cfg_b.toml",
        "[purify.clean]\nenable_denoise = false\n[purify.deskew]\nmin_deskew_deg = 4.0\n");
    const fs::path cfg_flat = write_text(temp.path(), "cfg_flat.toml",
                                         "[purify]\nenable_denoise = true\nmin_deskew_deg = 0.5\n");

    struct Case {
        fs::path path;
        const char* name;
        bool enable_denoise;
        double min_deskew_deg;
    };
    const Case cases[] = {
        {cfg_a, "cfgA", true, 0.5},
        {cfg_b, "cfgB", false, 4.0},
        {cfg_flat, "flat", true, 0.5},
    };
    for (const Case& item : cases) {
        INFO(item.name);
        common::Json explicit_config;
        auto merged = cli::load_merged_config_from(repo_configs(), {item.path}, &explicit_config);
        REQUIRE(merged.ok());
        const auto options =
            prepare(cli::RunOptions{}, merged.value(), explicit_config, InputClass::kP);
        REQUIRE(options.ok());
        CHECK(options.value().enable_denoise == item.enable_denoise);
        CHECK(options.value().min_deskew_deg == Catch::Approx(item.min_deskew_deg));
    }

    // 无 --config：P 类画像仍关闭去噪并把去斜门抬到 2°。
    const auto profile_only =
        prepare(cli::RunOptions{}, cli::load_merged_config_from(repo_configs(), {}).value(),
                common::Json::object(), InputClass::kP);
    REQUIRE(profile_only.ok());
    CHECK_FALSE(profile_only.value().enable_denoise);
    CHECK(profile_only.value().min_deskew_deg == Catch::Approx(2.0));
}

TEST_CASE("A3 CLI: 显式 flag 覆盖 config/类画像；--stitch-domain 仅显式时覆盖",
          "[cli][purify][class-profile]") {
    TempDir temp;
    const fs::path cfg_scan =
        write_text(temp.path(), "scan.toml", "[purify.stitch]\nstitch_domain = \"scan\"\n");
    common::Json explicit_config;
    auto merged = cli::load_merged_config_from(repo_configs(), {cfg_scan}, &explicit_config);
    REQUIRE(merged.ok());

    // 不传 --stitch-domain：config 的 scan 生效（旧 CLI 用默认 ordered_sequence 覆盖）。
    const auto from_config =
        prepare(cli::RunOptions{}, merged.value(), explicit_config, InputClass::kV);
    REQUIRE(from_config.ok());
    CHECK(from_config.value().stitch_domain == purify::StitchDomain::kScan);
    CHECK(from_config.value().system_stitch);

    cli::RunOptions run;
    run.stitch_domain = "video_row";
    run.input_max_side_px = 4000;
    run.page_max_side_px = 3000;
    run.dump = true;
    run.restack = true;
    const auto overridden = prepare(run, merged.value(), explicit_config, InputClass::kP);
    REQUIRE(overridden.ok());
    CHECK(overridden.value().stitch_domain == purify::StitchDomain::kVideoRow);
    CHECK(overridden.value().input_max_side_px == 4000);
    CHECK(overridden.value().page_max_side_px == 3000);
    CHECK(overridden.value().keep_page_mask);
    CHECK(overridden.value().restack);
    CHECK(overridden.value().detect_systems);
}

TEST_CASE("A3 CLI: --config 的显式 enable_denoise 在 P 类产物上可观察（cfgA/cfgB）",
          "[cli][purify][class-profile]") {
    TempDir temp;
    const fs::path scratch = temp.path() / "e2e";
    fs::create_directories(scratch);
    common::Image page = aiaomr::test_support::blank_rgb(400, 500);
    for (int line = 0; line < 5; ++line) {
        // 1px 谱线：P 默认关闭去噪时保留；显式开启去噪时被 3x3 中值抹掉。
        aiaomr::test_support::paint_line(page, 60 + line * 20, 30, 1);
    }
    const fs::path input_png = scratch / "page.png";
    REQUIRE(common::encode_png(page, input_png).ok());
    const fs::path cfg_a =
        write_text(scratch, "cfg_a.toml", "[purify.clean]\nenable_denoise = true\n");
    const fs::path cfg_b =
        write_text(scratch, "cfg_b.toml", "[purify.clean]\nenable_denoise = false\n");

    CwdGuard cwd(repo_configs().parent_path());
    const RunResult default_run = run_purify(input_png, scratch / "default", {});
    const RunResult run_a = run_purify(input_png, scratch / "cfg_a", {"--config", cfg_a.string()});
    const RunResult run_b = run_purify(input_png, scratch / "cfg_b", {"--config", cfg_b.string()});
    INFO("default: " << default_run.text);
    INFO("cfgA: " << run_a.text);
    INFO("cfgB: " << run_b.text);
    REQUIRE(default_run.code == 0);
    REQUIRE(run_a.code == 0);
    REQUIRE(run_b.code == 0);

    // 默认 P：类画像关闭去噪，与显式 enable_denoise=false 产物逐字节一致。
    const std::string default_png =
        read_text(scratch / "default" / "dump" / "purify" / "page_001.purified.png");
    const std::string b_png =
        read_text(scratch / "cfg_b" / "dump" / "purify" / "page_001.purified.png");
    const std::string a_png =
        read_text(scratch / "cfg_a" / "dump" / "purify" / "page_001.purified.png");
    REQUIRE_FALSE(default_png.empty());
    CHECK(default_png == b_png);
    // 显式 --config 优先于类画像：cfgA 开启去噪，产物与默认/cfgB 不同。
    CHECK(a_png != default_png);

    // 类画像的 8192 预算通过 CLI 事件可观察（不再由 CLI 常量提供）。
    CHECK(default_run.text.find("\"input_max_side_px\":8192") != std::string::npos);
    CHECK(default_run.text.find("\"page_max_side_px\":8192") != std::string::npos);
}
