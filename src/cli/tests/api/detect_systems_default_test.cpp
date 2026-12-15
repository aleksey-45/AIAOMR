// A1 切默认：detect_systems 默认开启的 CLI 端到端证据（合成页，非真实语料）。
// 不传 --detect-systems 也产出 systems.json/systems；显式 --detect-systems 兼容且输出一致；
// --restack 正常重排并落原页；RunOptions 默认值与 --help 说明同步。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "core/options.hpp"
#include "image.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;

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

fs::path scratch_dir() {
    const fs::path dir = fs::current_path() / "cli_detect_systems_tmp";
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir, ignored);
    return dir;
}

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

// CLI 从 cwd 的 configs/ 读取默认 TOML（缺文件即 E_CONFIG_ERROR）；ctest 的 cwd 在构建目录，
// 这里显式切到仓库根（AIAOMR_CONFIGS_DIR 的父目录），测试结束恢复。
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

// 走真实 run_cli 入口：--class P 跳过 AI、--rows staff,tab 声明行结构、--until purify 早退。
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

} // namespace

TEST_CASE("A1 CLI: RunOptions.detect_systems 默认开启且 restack 默认关闭",
          "[cli][purify][system]") {
    const aiaomr::cli::RunOptions defaults;
    CHECK(defaults.detect_systems);
    CHECK_FALSE(defaults.restack);
}

TEST_CASE("A1 CLI: 默认/兼容 flag/restack 三种调用都产出 purify systems", "[cli][purify][system]") {
    const fs::path dir = scratch_dir();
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

    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("A1 CLI: --detect-systems help 注明默认开启/兼容", "[cli][purify][system]") {
    std::vector<std::string> args{"aiaomr", "run", "--help"};
    std::vector<char*> argv;
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    std::string output;
    int code = 0;
    {
        StreamCapture capture;
        code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
        output = capture.out.str() + capture.err.str();
    }
    CHECK(code == 0);
    CHECK(output.find("--detect-systems") != std::string::npos);
    CHECK(output.find("compat") != std::string::npos);
    CHECK(output.find("default") != std::string::npos);
}
