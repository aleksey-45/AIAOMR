// P 页窗口流式（CLI）：3 页合成输入下 K=1/2/3 与默认（K=2）的产物/事件等价 —— 覆盖尾窗不满 K、
// review 逐窗合并、--no-review（keep=false 释放页图）、--dump-level full（整页 PNG 需保留页图）、
// --until write 的 GP 写出；事件保持批处理顺序（recognition.done* -> purify.done -> skeleton ->
// staff -> measure -> write -> run.finished），不因窗口数变化多/少事件。
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "catch_amalgamated.hpp"
#include "cli.hpp"
#include "core/options.hpp"
#include "image.hpp"
#include "io.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;

using aiaomr::test_support::blank_rgb;
using aiaomr::test_support::CwdGuard;
using aiaomr::test_support::paint_line;
using aiaomr::test_support::parse_event_lines;
using aiaomr::test_support::read_bytes;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::StreamCapture;

namespace {

constexpr int kPageWidth = 400;
constexpr int kPageHeight = 500;
constexpr uint8_t kInk = 30;

fs::path repo_root() {
    return fs::path(AIAOMR_CONFIGS_DIR).parent_path();
}

// 与 measure_stage_test 同构的 P 合成页：400×500，staff 5 线（60..140，线距 20）、TAB 4 线
// （230..320，弦距 30）；--rows staff,tab 严格配对，--class P 跳过 AI。每页 1 格 → 3 页 3 格。
common::Image make_score_page() {
    common::Image image = blank_rgb(kPageWidth, kPageHeight);
    for (int line = 0; line < 5; ++line)
        paint_line(image, 60 + line * 20, kInk, 2);
    for (int line = 0; line < 4; ++line)
        paint_line(image, 230 + line * 30, kInk, 2);
    return image;
}

struct CliRun {
    int code{0};
    std::string out;
    std::string err;
};

struct Probe {
    fs::path scratch;
    std::vector<std::string> pages;
};

// 3 页输入 + 指定 until/dump/review + 额外参数（--window-pages N 等）。
CliRun run_probe(const Probe& probe, const std::string& name, const std::string& until, bool review,
                 const std::string& dump_level, const std::vector<std::string>& extra) {
    const fs::path out = probe.scratch / name / "out";
    const fs::path review_root = probe.scratch / name / "review";
    std::vector<std::string> args{"aiaomr", "run", "--input"};
    for (const std::string& page : probe.pages)
        args.push_back(page);
    args.insert(args.end(),
                {"--out", out.string(), "--song", "probe", "--class", "P", "--rows", "staff,tab",
                 "--until", until, "--dump", "--dump-level", dump_level, "--json"});
    if (review) {
        args.insert(args.end(), {"--review", "--review-root", review_root.string(),
                                 "--review-group", "P", "--review-level", "full"});
    }
    args.insert(args.end(), extra.begin(), extra.end());
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args)
        argv.push_back(arg.data());
    CliRun result;
    StreamCapture capture;
    {
        CwdGuard cwd(repo_root());
        result.code = aiaomr::cli::run_cli(static_cast<int>(argv.size()), argv.data());
    }
    result.out = capture.out.str();
    result.err = capture.err.str();
    return result;
}

std::set<std::string> tree_files(const fs::path& root) {
    std::set<std::string> files;
    if (!fs::is_directory(root))
        return files;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file()) {
            files.insert(fs::relative(entry.path(), root).generic_string());
        }
    }
    return files;
}

// 目录树逐字节一致；skip 内文件只查存在/路径（purify report 的 duration_ms 属计时噪声）。
void check_same_tree(const fs::path& left, const fs::path& right,
                     const std::set<std::string>& skip = {}) {
    const std::set<std::string> left_files = tree_files(left);
    const std::set<std::string> right_files = tree_files(right);
    std::set<std::string> left_kept;
    std::set<std::string> right_kept;
    for (const std::string& file : left_files) {
        if (skip.count(file) == 0)
            left_kept.insert(file);
    }
    for (const std::string& file : right_files) {
        if (skip.count(file) == 0)
            right_kept.insert(file);
    }
    CHECK(left_kept == right_kept);
    for (const std::string& file : left_kept) {
        if (right_kept.count(file) == 0)
            continue;
        INFO("file: " << file);
        CHECK(read_bytes(left / file) == read_bytes(right / file));
    }
}

std::vector<std::string> event_names(const CliRun& run) {
    std::vector<std::string> names;
    for (const common::Json& event : parse_event_lines(run.out)) {
        names.push_back(event.value("event", ""));
    }
    return names;
}

// 事件名序列必须与窗口数无关，且保持批处理顺序：recognition.done* -> purify.done -> skeleton ->
// staff -> measure -> write -> run.finished（skeleton.started 紧邻 skeleton.done 之前）。
void check_event_contract(const CliRun& run, const std::vector<std::string>& expected,
                          std::size_t pages) {
    const std::vector<std::string> names = event_names(run);
    CHECK(names == expected);
    const auto index_of = [&names](const std::string& name) {
        return static_cast<std::size_t>(std::find(names.begin(), names.end(), name) -
                                        names.begin());
    };
    const std::size_t first_purify = index_of("purify.done");
    std::size_t recognition_done = 0;
    for (const std::string& name : names)
        recognition_done += name == "recognition.done" ? 1 : 0;
    CHECK(recognition_done == pages);
    CHECK(first_purify > 0);
    CHECK(index_of("skeleton.started") == first_purify + 1);
    CHECK(index_of("skeleton.done") == first_purify + 2);
    CHECK(index_of("staff.done") > index_of("skeleton.done"));
    CHECK(index_of("measure.started") > index_of("staff.done"));
    CHECK(index_of("measure.done") > index_of("measure.started"));
    CHECK(names.back() == "run.finished");
}

} // namespace

TEST_CASE("CLI P 页窗口：3 页 K=1/2/3/默认 --until write review full 产物与事件等价",
          "[cli][window][review][write]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_probe");
    Probe probe{scratch, {}};
    for (const char* leaf : {"page_1.png", "page_2.png", "page_3.png"}) {
        REQUIRE(common::encode_png(make_score_page(), scratch / leaf).ok());
        probe.pages.push_back((scratch / leaf).string());
    }
    const CliRun k2 = run_probe(probe, "k2", "write", true, "eval", {"--window-pages", "2"});
    REQUIRE(k2.code == 0);
    // 3 页、K=2 → 窗口 [0,1] + 尾窗 [2]；K=1 → 3 窗；K=3/默认 → 整批。
    const std::vector<std::string> expected{
        "run.started",     "recognition.done", "recognition.done", "recognition.done",
        "purify.done",     "skeleton.started", "skeleton.done",    "staff.done",
        "measure.started", "measure.done",     "write.started",    "write.done",
        "review.render",   "run.finished"};
    check_event_contract(k2, expected, 3);
    const std::set<std::string> timing_only{"dump/purify/report.json"};
    for (const auto& [name, extra] : std::vector<std::pair<std::string, std::vector<std::string>>>{
             {"k1", {"--window-pages", "1"}}, {"k3", {"--window-pages", "3"}}, {"kdefault", {}}}) {
        INFO(name);
        const CliRun run = run_probe(probe, name, "write", true, "eval", extra);
        REQUIRE(run.code == 0);
        check_event_contract(run, expected, 3);
        CHECK(run.err == k2.err);
        check_same_tree(scratch / "k2" / "review", scratch / name / "review");
        check_same_tree(scratch / "k2" / "out", scratch / name / "out", timing_only);
    }
    // 3 页 3 格：GP 写出与合并 annotations/逐页 review 都在。
    REQUIRE(fs::is_regular_file(scratch / "k2" / "out" / "probe.gp"));
    CHECK(fs::is_regular_file(scratch / "k2" / "review" / "P" / "probe" / "json" /
                              "annotations.measure.review.json"));
    for (const char* page : {"page_001", "page_002", "page_003"}) {
        CHECK(fs::is_regular_file(scratch / "k2" / "review" / "P" / "probe" /
                                  (std::string(page) + ".measure.review.png")));
    }
}

TEST_CASE("CLI P 页窗口：--no-review 与 --dump-level full 下 K=1 与默认产物等价",
          "[cli][window][dump]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_probe_modes");
    Probe probe{scratch, {}};
    for (const char* leaf : {"page_1.png", "page_2.png", "page_3.png"}) {
        REQUIRE(common::encode_png(make_score_page(), scratch / leaf).ok());
        probe.pages.push_back((scratch / leaf).string());
    }
    const std::set<std::string> timing_only{"dump/purify/report.json"};
    // --no-review（keep=false：页图/裁片在窗口后释放）→ 直到 staff；无 review 目录。
    {
        const CliRun base = run_probe(probe, "noreview_k2", "staff", false, "eval", {});
        REQUIRE(base.code == 0);
        const CliRun k1 =
            run_probe(probe, "noreview_k1", "staff", false, "eval", {"--window-pages", "1"});
        REQUIRE(k1.code == 0);
        CHECK(event_names(base) == event_names(k1));
        CHECK(base.err == k1.err);
        check_same_tree(scratch / "noreview_k2" / "out", scratch / "noreview_k1" / "out",
                        timing_only);
        CHECK_FALSE(fs::exists(scratch / "noreview_k2" / "review"));
    }
    // --dump-level full（整页 PNG/裁片子图需保留页图）→ 直到 measure + review full。
    {
        const CliRun base = run_probe(probe, "full_k2", "measure", true, "full", {});
        REQUIRE(base.code == 0);
        const CliRun k1 =
            run_probe(probe, "full_k1", "measure", true, "full", {"--window-pages", "1"});
        REQUIRE(k1.code == 0);
        CHECK(event_names(base) == event_names(k1));
        CHECK(base.err == k1.err);
        check_same_tree(scratch / "full_k2" / "review", scratch / "full_k1" / "review");
        check_same_tree(scratch / "full_k2" / "out", scratch / "full_k1" / "out", timing_only);
        // full dump 保留整页净化图（K=1 逐窗释放页图不得误删 full dump 需要的页图）。
        CHECK(fs::is_regular_file(scratch / "full_k2" / "out" / "dump" / "purify" / "report.json"));
        CHECK_FALSE(tree_files(scratch / "full_k2" / "out" / "dump").empty());
    }
}
