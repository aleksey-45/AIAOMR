// Round 2（全类页窗口）CLI 端到端：V/auto→V/auto→P、--until purify、--dump-level full、
// --until recognition、P --restack 在 K=1/K=2 下产物/事件等价；V full review 走增量行重排
// （hanabi 5 源页 → 2 目标页；minimal 只写第 1 源页）；auto→V 与显式 V 仅 recognition profile
// 元数据/提示 stderr 不同（stub vs class-hint），其它产物逐字节一致。
#include <algorithm>
#include <cstdint>
#include <cstdio>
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

// 与 window_streaming_test / measure_stage_test 同构的 P 合成页（400×500，staff 5 线 + TAB 4 线）。
common::Image make_score_page() {
    common::Image image = blank_rgb(kPageWidth, kPageHeight);
    for (int line = 0; line < 5; ++line)
        paint_line(image, 60 + line * 20, kInk, 2);
    for (int line = 0; line < 4; ++line)
        paint_line(image, 230 + line * 30, kInk, 2);
    return image;
}

std::vector<std::string> hanabi_images() {
    std::vector<std::string> pages;
    for (const auto& entry :
         fs::directory_iterator(repo_root() / "assessment" / "V" / "bass" / "hanabi" / "images")) {
        if (entry.is_regular_file() && entry.path().extension() == ".png") {
            pages.push_back(entry.path().string());
        }
    }
    std::sort(pages.begin(), pages.end());
    return pages;
}

struct CliRun {
    int code{0};
    std::string out;
    std::string err;
};

struct RunSpec {
    std::vector<std::string> inputs;
    std::string song{"probe"};
    std::string class_arg{"P"}; // P | V | auto
    std::string stub;           // auto 时的 stub 类（P/V）
    std::vector<std::string> rows;
    std::string until{"measure"};
    std::string dump_level{"eval"};
    std::string review_level; // ""=no review；full / minimal
    std::string group{"P"};
    bool json{true};
    std::vector<std::string> extra;
};

CliRun run_probe(const fs::path& scratch, const std::string& name, const RunSpec& spec) {
    const fs::path out = scratch / name / "out";
    const fs::path review_root = scratch / name / "review";
    std::vector<std::string> args{"aiaomr", "run", "--input"};
    for (const std::string& input : spec.inputs)
        args.push_back(input);
    args.insert(args.end(), {"--out", out.string(), "--song", spec.song, "--until", spec.until,
                             "--dump", "--dump-level", spec.dump_level});
    if (spec.json)
        args.push_back("--json");
    if (spec.class_arg == "auto") {
        args.insert(
            args.end(),
            {"--class", "auto", "--provider", "stub", "--stub-path",
             (repo_root() / "tools" / "assessment" / "fixtures" / "stub" / spec.stub).string()});
    } else {
        args.insert(args.end(), {"--class", spec.class_arg, "--provider", "deepseek"});
    }
    args.insert(args.end(), spec.rows.begin(), spec.rows.end());
    if (!spec.review_level.empty()) {
        args.insert(args.end(),
                    {"--review", "--review-root", review_root.string(), "--review-group",
                     spec.group, "--review-level", spec.review_level});
    }
    args.insert(args.end(), spec.extra.begin(), spec.extra.end());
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

bool is_timing_or_profile(const std::string& file, bool skip_profiles) {
    if (file == "dump/purify/report.json")
        return true; // duration_ms 计时噪声
    return skip_profiles && file.find(".profile.json") != std::string::npos;
}

// 目录树逐字节一致；默认只跳过 purify report 的 duration_ms（skip_profiles 用于 auto↔显式
// 对比：recognition profile 的 provider/confidence 元数据本就不同）。
void check_same_tree(const fs::path& left, const fs::path& right, bool skip_profiles = false) {
    const std::set<std::string> left_files = tree_files(left);
    const std::set<std::string> right_files = tree_files(right);
    std::set<std::string> left_kept;
    std::set<std::string> right_kept;
    for (const std::string& file : left_files) {
        if (!is_timing_or_profile(file, skip_profiles))
            left_kept.insert(file);
    }
    for (const std::string& file : right_files) {
        if (!is_timing_or_profile(file, skip_profiles))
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

// 事件名序列必须与窗口数无关（批处理顺序）；非 JSON stdout 行与 stderr 逐字节一致。
void check_events_and_streams(const CliRun& base, const CliRun& run, std::size_t pages) {
    const std::vector<std::string> names = event_names(base);
    CHECK(event_names(run) == names);
    CHECK(base.err == run.err);
    std::size_t recognition_done = 0;
    for (const std::string& name : names)
        recognition_done += name == "recognition.done" ? 1 : 0;
    CHECK(recognition_done == pages);
    CHECK(!names.empty());
    CHECK(names.back() == "run.finished");
}

std::string event_class(const CliRun& run) {
    for (const common::Json& event : parse_event_lines(run.out)) {
        if (event.value("event", "") == "recognition.done") {
            return event["data"].value("class", "");
        }
    }
    return "";
}

bool has_review_png(const fs::path& review, const std::string& group, const std::string& song,
                    const std::string& stage, int page) {
    char name[64];
    std::snprintf(name, sizeof(name), "page_%03d.%s.review.png", page, stage.c_str());
    return fs::is_regular_file(review / group / song / name);
}

RunSpec p_synth(const ScratchDir& scratch, std::string name_tag = "") {
    (void)name_tag;
    RunSpec spec;
    for (const char* leaf : {"page_1.png", "page_2.png", "page_3.png"}) {
        spec.inputs.push_back((scratch / leaf).string());
    }
    spec.rows = {"--rows", "staff,tab"};
    return spec;
}

RunSpec v_hanabi() {
    RunSpec spec;
    spec.inputs = hanabi_images();
    spec.song = "hanabi";
    spec.class_arg = "V";
    spec.group = "V";
    return spec;
}

} // namespace

TEST_CASE("round2: 合成 3 页 auto→P/P K=1 vs K=2 等价（--until write review full）",
          "[cli][window][auto]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_auto_p");
    for (const char* leaf : {"page_1.png", "page_2.png", "page_3.png"}) {
        REQUIRE(common::encode_png(make_score_page(), scratch / leaf).ok());
    }
    RunSpec explicit_p = p_synth(scratch);
    explicit_p.until = "write";
    explicit_p.review_level = "full";
    const CliRun k2 = run_probe(scratch, "p_k2", explicit_p);
    REQUIRE(k2.code == 0);
    RunSpec k1_spec = explicit_p;
    k1_spec.extra = {"--window-pages", "1"};
    const CliRun k1 = run_probe(scratch, "p_k1", k1_spec);
    REQUIRE(k1.code == 0);
    check_events_and_streams(k2, k1, 3);
    check_same_tree(scratch / "p_k2" / "out", scratch / "p_k1" / "out");
    check_same_tree(scratch / "p_k2" / "review", scratch / "p_k1" / "review");
    // auto→P（stub P + --rows staff,tab）：流式 purify + 窗口；K=1/2 等价，事件识别为 P。
    RunSpec auto_p = explicit_p;
    auto_p.class_arg = "auto";
    auto_p.stub = "P";
    const CliRun auto_k2 = run_probe(scratch, "auto_k2", auto_p);
    REQUIRE(auto_k2.code == 0);
    CHECK(event_class(auto_k2) == "P");
    RunSpec auto_k1 = auto_p;
    auto_k1.extra = {"--window-pages", "1"};
    const CliRun auto_k1_run = run_probe(scratch, "auto_k1", auto_k1);
    REQUIRE(auto_k1_run.code == 0);
    check_events_and_streams(auto_k2, auto_k1_run, 3);
    check_same_tree(scratch / "auto_k2" / "out", scratch / "auto_k1" / "out");
    check_same_tree(scratch / "auto_k2" / "review", scratch / "auto_k1" / "review");
    // auto→P vs 显式 P：仅 recognition profile 元数据（provider/confidence）不同。
    check_same_tree(scratch / "p_k2" / "out", scratch / "auto_k2" / "out", true);
    check_same_tree(scratch / "p_k2" / "review", scratch / "auto_k2" / "review", true);
}

TEST_CASE("round2: P --until purify（eval/full dump + review full）与 --restack K=1 vs K=2 等价",
          "[cli][window][purify][restack]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_p_purify");
    for (const char* leaf : {"page_1.png", "page_2.png", "page_3.png"}) {
        REQUIRE(common::encode_png(make_score_page(), scratch / leaf).ok());
    }
    // --until purify：eval dump + review full（净化页 review 逐窗追加 annotations）。
    RunSpec purify = p_synth(scratch);
    purify.until = "purify";
    purify.review_level = "full";
    const CliRun p_k2 = run_probe(scratch, "purify_k2", purify);
    REQUIRE(p_k2.code == 0);
    RunSpec purify_k1 = purify;
    purify_k1.extra = {"--window-pages", "1"};
    const CliRun p_k1 = run_probe(scratch, "purify_k1", purify_k1);
    REQUIRE(p_k1.code == 0);
    check_events_and_streams(p_k2, p_k1, 3);
    check_same_tree(scratch / "purify_k2" / "out", scratch / "purify_k1" / "out");
    check_same_tree(scratch / "purify_k2" / "review", scratch / "purify_k1" / "review");
    CHECK(fs::is_regular_file(scratch / "purify_k2" / "out" / "dump" / "purify" /
                              "annotations.json"));
    CHECK_FALSE(fs::exists(scratch / "purify_k2" / "out" / "dump" / "skeleton"));
    CHECK(fs::is_regular_file(scratch / "purify_k2" / "review" / "P" / "probe" / "json" /
                              "annotations.purify.review.json"));
    CHECK(has_review_png(scratch / "purify_k2" / "review", "P", "probe", "purify", 1));
    // --until purify + --dump-level full：页 PNG 在窗口内写出，annotations 逐窗追加。
    RunSpec full = purify;
    full.dump_level = "full";
    const CliRun f_k2 = run_probe(scratch, "purify_full_k2", full);
    REQUIRE(f_k2.code == 0);
    RunSpec full_k1 = full;
    full_k1.extra = {"--window-pages", "1"};
    const CliRun f_k1 = run_probe(scratch, "purify_full_k1", full_k1);
    REQUIRE(f_k1.code == 0);
    check_events_and_streams(f_k2, f_k1, 3);
    check_same_tree(scratch / "purify_full_k2" / "out", scratch / "purify_full_k1" / "out");
    check_same_tree(scratch / "purify_full_k2" / "review", scratch / "purify_full_k1" / "review");
    for (int page = 1; page <= 3; ++page) {
        char name[64];
        std::snprintf(name, sizeof(name), "page_%03d.purified.png", page);
        CHECK(fs::is_regular_file(scratch / "purify_full_k2" / "out" / "dump" / "purify" / name));
    }
    // --restack（P 非流式：整批 purify 后按 K 补跑窗口）：K=1/2 等价；auto→P restack 同产物。
    RunSpec restack = p_synth(scratch);
    restack.until = "measure";
    restack.review_level = "full";
    restack.extra = {"--restack"};
    const CliRun r_k2 = run_probe(scratch, "restack_k2", restack);
    REQUIRE(r_k2.code == 0);
    RunSpec restack_k1 = restack;
    restack_k1.extra = {"--restack", "--window-pages", "1"};
    const CliRun r_k1 = run_probe(scratch, "restack_k1", restack_k1);
    REQUIRE(r_k1.code == 0);
    check_events_and_streams(r_k2, r_k1, 3);
    check_same_tree(scratch / "restack_k2" / "out", scratch / "restack_k1" / "out");
    check_same_tree(scratch / "restack_k2" / "review", scratch / "restack_k1" / "review");
    RunSpec auto_restack = restack;
    auto_restack.class_arg = "auto";
    auto_restack.stub = "P";
    const CliRun ar_k2 = run_probe(scratch, "auto_restack_k2", auto_restack);
    REQUIRE(ar_k2.code == 0);
    check_same_tree(scratch / "restack_k2" / "out", scratch / "auto_restack_k2" / "out", true);
    check_same_tree(scratch / "restack_k2" / "review", scratch / "auto_restack_k2" / "review",
                    true);
}

TEST_CASE("round2: --until recognition 不产 purify/skeleton 产物，K 无关（P 合成 + V hanabi）",
          "[cli][window][recognition]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_recognition");
    for (const char* leaf : {"page_1.png", "page_2.png", "page_3.png"}) {
        REQUIRE(common::encode_png(make_score_page(), scratch / leaf).ok());
    }
    RunSpec p = p_synth(scratch);
    p.until = "recognition";
    const CliRun p_k2 = run_probe(scratch, "p_rec_k2", p);
    REQUIRE(p_k2.code == 0);
    RunSpec p_k1 = p;
    p_k1.extra = {"--window-pages", "1"};
    const CliRun p_k1_run = run_probe(scratch, "p_rec_k1", p_k1);
    REQUIRE(p_k1_run.code == 0);
    check_events_and_streams(p_k2, p_k1_run, 3);
    check_same_tree(scratch / "p_rec_k2" / "out", scratch / "p_rec_k1" / "out");
    CHECK(fs::is_regular_file(scratch / "p_rec_k2" / "out" / "dump" / "recognition" /
                              "page_001.profile.json"));
    CHECK_FALSE(fs::exists(scratch / "p_rec_k2" / "out" / "dump" / "purify"));
    CHECK_FALSE(fs::exists(scratch / "p_rec_k2" / "out" / "dump" / "skeleton"));
    RunSpec v = v_hanabi();
    v.until = "recognition";
    const CliRun v_k2 = run_probe(scratch, "v_rec_k2", v);
    REQUIRE(v_k2.code == 0);
    CHECK(event_class(v_k2) == "V");
    RunSpec v_k1 = v;
    v_k1.extra = {"--window-pages", "1"};
    const CliRun v_k1_run = run_probe(scratch, "v_rec_k1", v_k1);
    REQUIRE(v_k1_run.code == 0);
    check_events_and_streams(v_k2, v_k1_run, 5);
    check_same_tree(scratch / "v_rec_k2" / "out", scratch / "v_rec_k1" / "out");
    CHECK_FALSE(fs::exists(scratch / "v_rec_k2" / "out" / "dump" / "purify"));
    CHECK_FALSE(fs::exists(scratch / "v_rec_k2" / "out" / "dump" / "skeleton"));
}

TEST_CASE("round2: V hanabi K=1/2/4 full review（增量行重排）与其它口径等价",
          "[cli][window][v][fixture]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_v");
    // 全流程：--until write + review full（measure 阶段 relayout：5 源页 → 2 目标页）。
    RunSpec write_v = v_hanabi();
    write_v.until = "write";
    write_v.review_level = "full";
    const CliRun w_k2 = run_probe(scratch, "write_k2", write_v);
    REQUIRE(w_k2.code == 0);
    RunSpec w_k1 = write_v;
    w_k1.extra = {"--window-pages", "1"};
    const CliRun w_k1_run = run_probe(scratch, "write_k1", w_k1);
    REQUIRE(w_k1_run.code == 0);
    RunSpec w_k4 = write_v;
    w_k4.extra = {"--window-pages", "4"};
    const CliRun w_k4_run = run_probe(scratch, "write_k4", w_k4);
    REQUIRE(w_k4_run.code == 0);
    for (const CliRun* other : {&w_k1_run, &w_k4_run}) {
        check_events_and_streams(w_k2, *other, 5);
        check_same_tree(scratch / "write_k2" / "out",
                        scratch / (other == &w_k1_run ? "write_k1" : "write_k4") / "out");
        check_same_tree(scratch / "write_k2" / "review",
                        scratch / (other == &w_k1_run ? "write_k1" : "write_k4") / "review");
    }
    CHECK(fs::is_regular_file(scratch / "write_k2" / "out" / "hanabi.gp"));
    // 目标页 = 2（page_001/002.measure.review.png）；json annotations 覆盖两页。
    CHECK(has_review_png(scratch / "write_k2" / "review", "V", "hanabi", "measure", 1));
    CHECK(has_review_png(scratch / "write_k2" / "review", "V", "hanabi", "measure", 2));
    CHECK_FALSE(has_review_png(scratch / "write_k2" / "review", "V", "hanabi", "measure", 3));
    // review minimal：只写第 1 源页（1 个目标页）。
    RunSpec minimal = v_hanabi();
    minimal.review_level = "minimal";
    const CliRun m_k2 = run_probe(scratch, "minimal_k2", minimal);
    REQUIRE(m_k2.code == 0);
    RunSpec m_k1 = minimal;
    m_k1.extra = {"--window-pages", "1"};
    const CliRun m_k1_run = run_probe(scratch, "minimal_k1", m_k1);
    REQUIRE(m_k1_run.code == 0);
    check_events_and_streams(m_k2, m_k1_run, 5);
    check_same_tree(scratch / "minimal_k2" / "out", scratch / "minimal_k1" / "out");
    check_same_tree(scratch / "minimal_k2" / "review", scratch / "minimal_k1" / "review");
    CHECK(has_review_png(scratch / "minimal_k2" / "review", "V", "hanabi", "measure", 1));
    CHECK_FALSE(has_review_png(scratch / "minimal_k2" / "review", "V", "hanabi", "measure", 2));
    // --no-review：无 review 目录，out 等价。
    RunSpec noreview = v_hanabi();
    const CliRun n_k2 = run_probe(scratch, "noreview_k2", noreview);
    REQUIRE(n_k2.code == 0);
    RunSpec n_k1 = noreview;
    n_k1.extra = {"--window-pages", "1"};
    const CliRun n_k1_run = run_probe(scratch, "noreview_k1", n_k1);
    REQUIRE(n_k1_run.code == 0);
    check_events_and_streams(n_k2, n_k1_run, 5);
    check_same_tree(scratch / "noreview_k2" / "out", scratch / "noreview_k1" / "out");
    CHECK_FALSE(fs::exists(scratch / "noreview_k2" / "review"));
    // --dump-level full：窗口内写整页 PNG + 逐窗 annotations；K=1 vs K=2 一致。
    RunSpec full = v_hanabi();
    full.dump_level = "full";
    full.review_level = "full";
    const CliRun f_k2 = run_probe(scratch, "full_k2", full);
    REQUIRE(f_k2.code == 0);
    RunSpec f_k1 = full;
    f_k1.extra = {"--window-pages", "1"};
    const CliRun f_k1_run = run_probe(scratch, "full_k1", f_k1);
    REQUIRE(f_k1_run.code == 0);
    check_events_and_streams(f_k2, f_k1_run, 5);
    check_same_tree(scratch / "full_k2" / "out", scratch / "full_k1" / "out");
    check_same_tree(scratch / "full_k2" / "review", scratch / "full_k1" / "review");
    for (int page = 1; page <= 5; ++page) {
        char name[64];
        std::snprintf(name, sizeof(name), "page_%03d.purified.png", page);
        CHECK(fs::is_regular_file(scratch / "full_k2" / "out" / "dump" / "purify" / name));
    }
    CHECK(
        fs::is_regular_file(scratch / "full_k2" / "out" / "dump" / "purify" / "annotations.json"));
    // --until skeleton / staff 的 full review 也走增量行重排（2 目标页）。
    for (const std::string& stage : {"skeleton", "staff"}) {
        RunSpec spec = v_hanabi();
        spec.until = stage;
        spec.review_level = "full";
        const CliRun base = run_probe(scratch, stage + "_k2", spec);
        REQUIRE(base.code == 0);
        RunSpec k1 = spec;
        k1.extra = {"--window-pages", "1"};
        const CliRun run = run_probe(scratch, stage + "_k1", k1);
        REQUIRE(run.code == 0);
        check_events_and_streams(base, run, 5);
        check_same_tree(scratch / (stage + "_k2") / "out", scratch / (stage + "_k1") / "out");
        check_same_tree(scratch / (stage + "_k2") / "review", scratch / (stage + "_k1") / "review");
        CHECK(has_review_png(scratch / (stage + "_k2") / "review", "V", "hanabi", stage, 1));
        CHECK(has_review_png(scratch / (stage + "_k2") / "review", "V", "hanabi", stage, 2));
        CHECK_FALSE(has_review_png(scratch / (stage + "_k2") / "review", "V", "hanabi", stage, 3));
    }
    // --until purify：净化页 review 为 5 源页（逐页），eval 与 full dump 均 K 无关。
    RunSpec purify = v_hanabi();
    purify.until = "purify";
    purify.review_level = "full";
    const CliRun p_k2 = run_probe(scratch, "purify_k2", purify);
    REQUIRE(p_k2.code == 0);
    RunSpec p_k1 = purify;
    p_k1.extra = {"--window-pages", "1"};
    const CliRun p_k1_run = run_probe(scratch, "purify_k1", p_k1);
    REQUIRE(p_k1_run.code == 0);
    check_events_and_streams(p_k2, p_k1_run, 5);
    check_same_tree(scratch / "purify_k2" / "out", scratch / "purify_k1" / "out");
    check_same_tree(scratch / "purify_k2" / "review", scratch / "purify_k1" / "review");
    for (int page = 1; page <= 5; ++page) {
        CHECK(has_review_png(scratch / "purify_k2" / "review", "V", "hanabi", "purify", page));
    }
    CHECK_FALSE(fs::exists(scratch / "purify_k2" / "out" / "dump" / "skeleton"));
    RunSpec purify_full = purify;
    purify_full.dump_level = "full";
    const CliRun pf_k2 = run_probe(scratch, "purify_full_k2", purify_full);
    REQUIRE(pf_k2.code == 0);
    RunSpec pf_k1 = purify_full;
    pf_k1.extra = {"--window-pages", "1"};
    const CliRun pf_k1_run = run_probe(scratch, "purify_full_k1", pf_k1);
    REQUIRE(pf_k1_run.code == 0);
    check_events_and_streams(pf_k2, pf_k1_run, 5);
    check_same_tree(scratch / "purify_full_k2" / "out", scratch / "purify_full_k1" / "out");
    check_same_tree(scratch / "purify_full_k2" / "review", scratch / "purify_full_k1" / "review");
    for (int page = 1; page <= 5; ++page) {
        char name[64];
        std::snprintf(name, sizeof(name), "page_%03d.purified.png", page);
        CHECK(fs::is_regular_file(scratch / "purify_full_k2" / "out" / "dump" / "purify" / name));
    }
}

TEST_CASE("round2: 真实 V hanabi auto→V K=1 vs K=2 等价，与显式 V 仅 profile 元数据不同",
          "[cli][window][v][auto][fixture]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_auto_v");
    RunSpec auto_v = v_hanabi();
    auto_v.class_arg = "auto";
    auto_v.stub = "V";
    auto_v.review_level = "full";
    const CliRun auto_k2 = run_probe(scratch, "auto_k2", auto_v);
    REQUIRE(auto_k2.code == 0);
    CHECK(event_class(auto_k2) == "V");
    RunSpec auto_k1 = auto_v;
    auto_k1.extra = {"--window-pages", "1"};
    const CliRun auto_k1_run = run_probe(scratch, "auto_k1", auto_k1);
    REQUIRE(auto_k1_run.code == 0);
    check_events_and_streams(auto_k2, auto_k1_run, 5);
    check_same_tree(scratch / "auto_k2" / "out", scratch / "auto_k1" / "out");
    check_same_tree(scratch / "auto_k2" / "review", scratch / "auto_k1" / "review");
    // 与显式 V：out/review 除 recognition profile（stub vs class-hint 的 provider/confidence）
    // 及 purify report duration 外逐字节一致；事件名序与非 JSON stdout 行相同。
    RunSpec explicit_v = v_hanabi();
    explicit_v.review_level = "full";
    const CliRun explicit_k2 = run_probe(scratch, "explicit_k2", explicit_v);
    REQUIRE(explicit_k2.code == 0);
    check_same_tree(scratch / "explicit_k2" / "out", scratch / "auto_k2" / "out", true);
    check_same_tree(scratch / "explicit_k2" / "review", scratch / "auto_k2" / "review", true);
    CHECK(event_names(explicit_k2) == event_names(auto_k2));
}
