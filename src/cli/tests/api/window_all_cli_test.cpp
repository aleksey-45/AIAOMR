// round 2（全类页窗口）：auto→P 净化流式、P 全 dump / --until purify / --until recognition、
// V 页窗口 + 增量行重排 review（hanabi 5 源页 → 2 目标页）、auto→V；S 不专门测试（用户要求）。
#include <cstdint>
#include <filesystem>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "catch_amalgamated.hpp"
#include "cli.hpp"
#include "image.hpp"
#include "io.hpp"
#include "core/options.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;

using aiaomr::test_support::blank_rgb;
using aiaomr::test_support::CwdGuard;
using aiaomr::test_support::find_event;
using aiaomr::test_support::paint_line;
using aiaomr::test_support::parse_event_lines;
using aiaomr::test_support::read_bytes;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::StreamCapture;

namespace {

fs::path repo_root() {
    return fs::path(AIAOMR_CONFIGS_DIR).parent_path();
}

// 与 purify 系统行单测同构的 P 合成页：400×500，staff 5 线（60..140）、TAB 4 线（230..320）；
// --rows staff,tab 严格配对，--class P 跳过 AI。
common::Image make_score_page() {
    common::Image image = blank_rgb(400, 500);
    for (int line = 0; line < 5; ++line) {
        paint_line(image, 60 + line * 20, 30, 2);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(image, 230 + line * 30, 30, 2);
    }
    return image;
}

struct CliRun {
    int code{0};
    std::string out;
    std::string err;
};

CliRun run_cli(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (const std::string& arg : args) {
        argv.push_back(const_cast<char*>(arg.c_str()));
    }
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

// 目录下全部普通文件的相对路径（generic，升序）。
std::set<std::string> tree_files(const fs::path& root) {
    std::set<std::string> files;
    if (!fs::is_directory(root)) {
        return files;
    }
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file()) {
            files.insert(fs::relative(entry.path(), root).generic_string());
        }
    }
    return files;
}

// 比较两棵树（skip 谓词命中的相对路径两侧都忽略）。用 sha256 比较：失败时 Catch2 只打印
// 短摘要，不把 PNG 二进制塞进报告。
template <typename Skip>
void check_same_tree(const fs::path& left, const fs::path& right, Skip skip) {
    std::set<std::string> left_files = tree_files(left);
    std::set<std::string> right_files = tree_files(right);
    std::erase_if(left_files, skip);
    std::erase_if(right_files, skip);
    CHECK(left_files == right_files);
    for (const std::string& file : left_files) {
        if (right_files.count(file) == 0) {
            continue;
        }
        const std::vector<std::uint8_t> left_bytes = read_bytes(left / file);
        const std::vector<std::uint8_t> right_bytes = read_bytes(right / file);
        INFO("file: " << file);
        CHECK(common::sha256_hex(std::span<const std::uint8_t>(left_bytes)) ==
              common::sha256_hex(std::span<const std::uint8_t>(right_bytes)));
    }
}

bool is_profile_or_cache(const std::string& file) {
    return file.rfind("cache/", 0) == 0 ||
           (file.size() >= 13 && file.compare(file.size() - 13, 13, ".profile.json") == 0);
}

// 事件比较用：去掉耗时/路径字段（计时值每次都不同；run/stub 目录不同）。
common::Json normalized(const common::Json& value) {
    if (value.is_object()) {
        common::Json result = common::Json::object();
        for (auto it = value.begin(); it != value.end(); ++it) {
            const std::string& key = it.key();
            if (key == "timings_ms" || key == "duration_ms" || key == "cells_ms" ||
                key == "review_render_ms" || key == "measure_cell_ms" || key == "total_ms") {
                continue;
            }
            result[key] = key == "out" ? common::Json("<run>") : normalized(it.value());
        }
        return result;
    }
    if (value.is_array()) {
        common::Json result = common::Json::array();
        for (const common::Json& item : value) {
            result.push_back(normalized(item));
        }
        return result;
    }
    return value;
}

std::vector<std::string> event_names(const std::vector<common::Json>& events) {
    std::vector<std::string> names;
    names.reserve(events.size());
    for (const common::Json& event : events) {
        names.push_back(event.value("event", ""));
    }
    return names;
}

// 从 from_event 起（含）比较事件（去耗时/路径后逐字段相同）。
void check_events_from(const std::vector<common::Json>& left,
                       const std::vector<common::Json>& right, const std::string& from_event) {
    auto start_of = [&](const std::vector<common::Json>& events) {
        for (std::size_t index = 0; index < events.size(); ++index) {
            if (events[index].value("event", "") == from_event) {
                return index;
            }
        }
        return events.size();
    };
    const std::size_t left_start = start_of(left);
    const std::size_t right_start = start_of(right);
    REQUIRE(left_start < left.size());
    REQUIRE(right_start < right.size());
    REQUIRE(left.size() - left_start == right.size() - right_start);
    for (std::size_t offset = 0; offset < left.size() - left_start; ++offset) {
        INFO("event: " << left[left_start + offset].value("event", ""));
        CHECK(normalized(left[left_start + offset]) == normalized(right[right_start + offset]));
    }
}

// P 合成页的基础参数（--rows staff,tab；--class 由调用方给）。
std::vector<std::string> p_args(const fs::path& run_dir, const std::string& class_arg) {
    return {"aiaomr",
            "run",
            "--input",
            (run_dir / "in" / "page_1.png").string(),
            (run_dir / "in" / "page_2.png").string(),
            "--out",
            (run_dir / "out").string(),
            "--song",
            "probe",
            "--class",
            class_arg,
            "--rows",
            "staff,tab"};
}

void add_p_dump_review(std::vector<std::string>& args, const fs::path& run_dir,
                       const std::string& until, const std::string& dump_level,
                       const std::string& review_level, bool review) {
    args.insert(args.end(), {"--until", until, "--dump", "--dump-level", dump_level, "--json"});
    if (review) {
        args.insert(args.end(), {"--review", "--review-root", (run_dir / "review").string(),
                                 "--review-group", "P", "--review-level", review_level});
    } else {
        args.push_back("--no-review");
    }
}

// hanabi V 语料（真实 5 帧；只用这一个 V 单元做 CLI 快速回归）。
std::vector<std::string> hanabi_images() {
    const auto manifest = common::parse_json_file(repo_root() / "assessment" / "V" / "bass" /
                                                  "hanabi" / "manifest.json");
    REQUIRE(manifest.ok());
    std::vector<std::string> images;
    for (const common::Json& item : manifest.value().at("images")) {
        images.push_back(
            (repo_root() / "assessment" / "V" / "bass" / "hanabi" / item.get<std::string>())
                .string());
    }
    return images;
}

std::vector<std::string> v_args(const fs::path& run_dir, const std::string& until,
                                const std::string& dump_level, const std::string& review_level,
                                bool review, int window_pages, bool auto_class) {
    std::vector<std::string> args{"aiaomr", "run", "--input"};
    for (const std::string& image : hanabi_images()) {
        args.push_back(image);
    }
    args.insert(args.end(), {"--out", (run_dir / "out").string(), "--song", "hanabi"});
    if (auto_class) {
        args.insert(args.end(),
                    {"--class", "auto", "--provider", "stub", "--stub-path",
                     (repo_root() / "tools" / "assessment" / "fixtures" / "stub" / "V").string()});
    } else {
        args.insert(args.end(), {"--class", "V", "--provider", "deepseek"});
    }
    args.insert(args.end(), {"--until", until, "--dump", "--dump-level", dump_level, "--json"});
    if (review) {
        args.insert(args.end(), {"--review", "--review-root", (run_dir / "review").string(),
                                 "--review-group", "V", "--review-level", review_level});
    } else {
        args.push_back("--no-review");
    }
    args.insert(args.end(), {"--window-pages", std::to_string(window_pages)});
    return args;
}

} // namespace

TEST_CASE("round2: auto→P 与显式 P 产物等价，且净化走 append 流式", "[cli][window][auto][events]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_auto_p_tmp");
    for (const std::string& name : {"auto", "auto_k1", "explicit"}) {
        fs::create_directories(scratch / name / "in");
        for (int page = 1; page <= 2; ++page) {
            REQUIRE(
                common::encode_png(make_score_page(), scratch / name / "in" /
                                                          ("page_" + std::to_string(page) + ".png"))
                    .ok());
        }
    }
    std::vector<std::string> auto_args = p_args(scratch / "auto", "auto");
    auto_args.insert(auto_args.end(),
                     {"--provider", "stub", "--stub-path",
                      (repo_root() / "tools" / "assessment" / "fixtures" / "stub" / "P").string()});
    add_p_dump_review(auto_args, scratch / "auto", "measure", "eval", "full", true);
    auto_args.insert(auto_args.end(), {"--measure-index", "1"});
    const CliRun auto_run = run_cli(auto_args);
    std::vector<std::string> explicit_args = p_args(scratch / "explicit", "P");
    add_p_dump_review(explicit_args, scratch / "explicit", "measure", "eval", "full", true);
    explicit_args.insert(explicit_args.end(), {"--measure-index", "1"});
    const CliRun explicit_run = run_cli(explicit_args);
    REQUIRE(auto_run.code == 0);
    REQUIRE(explicit_run.code == 0);

    const std::vector<common::Json> auto_events = parse_event_lines(auto_run.out);
    const std::vector<common::Json> explicit_events = parse_event_lines(explicit_run.out);
    CHECK(event_names(auto_events) == event_names(explicit_events));
    // auto 识别事件 provider 不同（stub vs class-hint）；purify.done 起必须逐字段相同。
    check_events_from(auto_events, explicit_events, "purify.done");
    const common::Json* purify_done = find_event(auto_events, "purify.done");
    REQUIRE(purify_done != nullptr);
    CHECK((*purify_done)["data"].at("pages").get<int>() == 2);
    CHECK((*purify_done)["data"].at("class") == "P");

    // 产物等价：识别 profile/cache 与 purify report 的 duration_ms 除外。
    const auto skip_auto_out = [](const auto& file) {
        return is_profile_or_cache(file) || file == "dump/purify/report.json";
    };
    check_same_tree(scratch / "auto" / "out", scratch / "explicit" / "out", skip_auto_out);
    check_same_tree(scratch / "auto" / "review", scratch / "explicit" / "review",
                    [](const auto& file) { return is_profile_or_cache(file); });
    CHECK(fs::is_regular_file(scratch / "auto" / "out" / "dump" / "measure" / "measure.json"));
    CHECK(fs::is_regular_file(scratch / "auto" / "review" / "P" / "probe" /
                              "measure_1.staff.review.png"));

    // auto→P 逐窗融合：K=1（净化为 2 个 1 页窗口，回调在净化循环内触发）与 K=2 产物/事件等价。
    std::vector<std::string> auto_k1_args = p_args(scratch / "auto_k1", "auto");
    auto_k1_args.insert(
        auto_k1_args.end(),
        {"--provider", "stub", "--stub-path",
         (repo_root() / "tools" / "assessment" / "fixtures" / "stub" / "P").string()});
    add_p_dump_review(auto_k1_args, scratch / "auto_k1", "measure", "eval", "full", true);
    auto_k1_args.insert(auto_k1_args.end(), {"--measure-index", "1", "--window-pages", "1"});
    const CliRun auto_k1 = run_cli(auto_k1_args);
    INFO("auto k1 err=" << auto_k1.err);
    REQUIRE(auto_k1.code == 0);
    check_events_from(parse_event_lines(auto_k1.out), auto_events, "purify.done");
    check_same_tree(scratch / "auto" / "out", scratch / "auto_k1" / "out", skip_auto_out);
    check_same_tree(scratch / "auto" / "review", scratch / "auto_k1" / "review",
                    [](const auto& file) { return is_profile_or_cache(file); });
}

TEST_CASE("round2: P 全 dump 与 --until purify 按页窗口写出且 K=1/K=2 等价",
          "[cli][window][purify][dump]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_purify_tmp");
    for (const std::string& name : {"measure_full_k1", "measure_full_k2", "purify_full_k1",
                                    "purify_full_k2", "purify_eval_k1", "purify_eval_k2"}) {
        fs::create_directories(scratch / name / "in");
        for (int page = 1; page <= 2; ++page) {
            REQUIRE(
                common::encode_png(make_score_page(), scratch / name / "in" /
                                                          ("page_" + std::to_string(page) + ".png"))
                    .ok());
        }
    }
    // (1) --until measure --dump-level full：页 PNG 逐窗写出、annotations 收尾覆盖、K 等价。
    for (const int k : {1, 2}) {
        std::vector<std::string> args =
            p_args(scratch / ("measure_full_k" + std::to_string(k)), "P");
        add_p_dump_review(args, scratch / ("measure_full_k" + std::to_string(k)), "measure", "full",
                          "full", true);
        args.insert(args.end(), {"--window-pages", std::to_string(k)});
        const CliRun run = run_cli(args);
        INFO("measure full k=" << k << " err=" << run.err);
        REQUIRE(run.code == 0);
    }
    const fs::path measure_dump = scratch / "measure_full_k2" / "out" / "dump" / "purify";
    CHECK(fs::is_regular_file(measure_dump / "page_001.purified.png"));
    CHECK(fs::is_regular_file(measure_dump / "page_002.purified.png"));
    CHECK(fs::is_regular_file(measure_dump / "annotations.json"));
    CHECK(fs::is_regular_file(measure_dump / "systems.json"));
    CHECK(fs::is_regular_file(measure_dump / "report.json"));
    const auto annotations = common::parse_json_file(measure_dump / "annotations.json");
    REQUIRE(annotations.ok());
    std::set<std::string> pages;
    for (const common::Json& item : annotations.value().at("items")) {
        pages.insert(item.at("image").get<std::string>());
    }
    CHECK(pages == std::set<std::string>{"page_001.purified.png", "page_002.purified.png"});
    check_same_tree(scratch / "measure_full_k1" / "out", scratch / "measure_full_k2" / "out",
                    [](const auto& file) { return file == "dump/purify/report.json"; });
    check_same_tree(scratch / "measure_full_k1" / "review", scratch / "measure_full_k2" / "review",
                    [](const auto&) { return false; });

    // (2) --until purify --dump-level full --review full：purify-only 流水线（无 skeleton 事件）。
    CliRun purify_runs[2];
    for (const int k : {1, 2}) {
        const fs::path run_dir = scratch / ("purify_full_k" + std::to_string(k));
        std::vector<std::string> args = p_args(run_dir, "P");
        add_p_dump_review(args, run_dir, "purify", "full", "full", true);
        args.insert(args.end(), {"--window-pages", std::to_string(k)});
        purify_runs[k - 1] = run_cli(args);
        INFO("purify full k=" << k << " err=" << purify_runs[k - 1].err);
        REQUIRE(purify_runs[k - 1].code == 0);
    }
    const std::vector<common::Json> purify_events = parse_event_lines(purify_runs[1].out);
    CHECK(event_names(purify_events) == std::vector<std::string>{"run.started", "recognition.done",
                                                                 "recognition.done", "purify.done",
                                                                 "review.render", "run.finished"});
    const fs::path purify_dump = scratch / "purify_full_k2" / "out" / "dump" / "purify";
    CHECK(fs::is_regular_file(purify_dump / "page_001.purified.png"));
    CHECK(fs::is_regular_file(purify_dump / "page_002.purified.png"));
    CHECK(fs::is_regular_file(purify_dump / "annotations.json"));
    CHECK(fs::is_regular_file(purify_dump / "systems.json"));
    CHECK(fs::is_regular_file(purify_dump / "report.json"));
    CHECK(fs::is_regular_file(scratch / "purify_full_k2" / "review" / "P" / "probe" /
                              "page_001.purify.review.png"));
    CHECK(fs::is_regular_file(scratch / "purify_full_k2" / "review" / "P" / "probe" /
                              "page_002.purify.review.png"));
    CHECK(fs::is_regular_file(scratch / "purify_full_k2" / "review" / "P" / "probe" / "json" /
                              "annotations.purify.review.json"));
    CHECK(fs::is_regular_file(scratch / "purify_full_k2" / "review" / "P" / "index.json"));
    check_same_tree(scratch / "purify_full_k1" / "out", scratch / "purify_full_k2" / "out",
                    [](const auto& file) { return file == "dump/purify/report.json"; });
    check_same_tree(scratch / "purify_full_k1" / "review", scratch / "purify_full_k2" / "review",
                    [](const auto&) { return false; });

    // (3) --until purify --dump-level eval --no-review：只写 JSON（无页 PNG/无 review 目录）。
    for (const int k : {1, 2}) {
        const fs::path run_dir = scratch / ("purify_eval_k" + std::to_string(k));
        std::vector<std::string> args = p_args(run_dir, "P");
        add_p_dump_review(args, run_dir, "purify", "eval", "full", false);
        args.insert(args.end(), {"--window-pages", std::to_string(k)});
        const CliRun run = run_cli(args);
        INFO("purify eval k=" << k << " err=" << run.err);
        REQUIRE(run.code == 0);
    }
    CHECK(fs::is_regular_file(scratch / "purify_eval_k2" / "out" / "dump" / "purify" /
                              "annotations.json"));
    CHECK(fs::is_regular_file(scratch / "purify_eval_k2" / "out" / "dump" / "purify" /
                              "systems.json"));
    CHECK_FALSE(fs::exists(scratch / "purify_eval_k2" / "out" / "dump" / "purify" /
                           "page_001.purified.png"));
    CHECK_FALSE(fs::exists(scratch / "purify_eval_k2" / "review"));
    check_same_tree(scratch / "purify_eval_k1" / "out", scratch / "purify_eval_k2" / "out",
                    [](const auto& file) { return file == "dump/purify/report.json"; });
}

TEST_CASE("round2: --until recognition 不净化、不产出 purify 产物", "[cli][window][recognition]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_recognition_tmp");
    fs::create_directories(scratch / "in");
    for (int page = 1; page <= 2; ++page) {
        REQUIRE(common::encode_png(make_score_page(),
                                   scratch / "in" / ("page_" + std::to_string(page) + ".png"))
                    .ok());
    }
    std::vector<std::string> args = p_args(scratch, "P");
    args.insert(args.end(), {"--until", "recognition", "--dump", "--dump-level", "full",
                             "--no-review", "--json"});
    const CliRun run = run_cli(args);
    INFO("until recognition err=" << run.err);
    REQUIRE(run.code == 0);
    const std::vector<common::Json> events = parse_event_lines(run.out);
    CHECK(event_names(events) == std::vector<std::string>{"run.started", "recognition.done",
                                                          "recognition.done", "run.finished"});
    const common::Json* finished = find_event(events, "run.finished");
    REQUIRE(finished != nullptr);
    CHECK((*finished)["data"].at("until") == "recognition");
    CHECK((*finished)["data"].at("pages").get<int>() == 2);
    CHECK(find_event(events, "purify.done") == nullptr);
    const fs::path out = scratch / "out";
    CHECK(fs::is_regular_file(out / "dump" / "recognition" / "page_001.profile.json"));
    CHECK(fs::is_regular_file(out / "dump" / "recognition" / "page_002.profile.json"));
    CHECK_FALSE(fs::exists(out / "dump" / "purify"));
    CHECK_FALSE(fs::exists(out / "dump" / "skeleton"));
    CHECK_FALSE(fs::exists(scratch / "review"));
}

TEST_CASE("round2: V 页窗口 + 增量行重排 review（hanabi）与 auto→V 等价",
          "[cli][window][v][review]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_window_all_v_tmp");
    // (1) 显式 V K=1 vs K=2（--until write，review full）：逐字节等价；源 5 页 → 目标 2 页。
    CliRun v_runs[2];
    for (const int k : {1, 2}) {
        v_runs[k - 1] = run_cli(
            v_args(scratch / ("k" + std::to_string(k)), "write", "eval", "full", true, k, false));
        INFO("V write k=" << k << " err=" << v_runs[k - 1].err);
        REQUIRE(v_runs[k - 1].code == 0);
    }
    const std::vector<common::Json> explicit_events = parse_event_lines(v_runs[1].out);
    const common::Json* purify_done = find_event(explicit_events, "purify.done");
    REQUIRE(purify_done != nullptr);
    CHECK((*purify_done)["data"].at("pages").get<int>() == 5);
    CHECK((*purify_done)["data"].at("class") == "V");
    const common::Json* finished = find_event(explicit_events, "run.finished");
    REQUIRE(finished != nullptr);
    // 增量行重排：目标页数 2（源 5 页）；只有 writer 路径会重排。
    CHECK((*finished)["data"].at("review_render_pages").get<int>() == 2);
    CHECK(fs::is_regular_file(scratch / "k2" / "review" / "V" / "hanabi" /
                              "page_001.measure.review.png"));
    CHECK(fs::is_regular_file(scratch / "k2" / "review" / "V" / "hanabi" /
                              "page_002.measure.review.png"));
    CHECK_FALSE(
        fs::exists(scratch / "k2" / "review" / "V" / "hanabi" / "page_003.measure.review.png"));
    CHECK(fs::is_regular_file(scratch / "k2" / "out" / "hanabi.gp"));
    check_same_tree(scratch / "k1" / "out", scratch / "k2" / "out",
                    [](const auto& file) { return file == "dump/purify/report.json"; });
    check_same_tree(scratch / "k1" / "review", scratch / "k2" / "review",
                    [](const auto&) { return false; });
    check_events_from(parse_event_lines(v_runs[0].out), explicit_events, "purify.done");

    // (2) auto→V（stub 分类 V）：与显式 V 的评分/review 产物等价（识别 profile/cache 除外）。
    const CliRun auto_v =
        run_cli(v_args(scratch / "auto_v", "write", "eval", "full", true, 2, true));
    INFO("auto V err=" << auto_v.err);
    REQUIRE(auto_v.code == 0);
    const std::vector<common::Json> auto_events = parse_event_lines(auto_v.out);
    check_events_from(auto_events, explicit_events, "purify.done");
    check_same_tree(scratch / "auto_v" / "out", scratch / "k2" / "out", [](const auto& file) {
        return is_profile_or_cache(file) || file == "dump/purify/report.json";
    });
    check_same_tree(scratch / "auto_v" / "review", scratch / "k2" / "review",
                    [](const auto& file) { return is_profile_or_cache(file); });

    // (3) V full dump：每源页 PNG 逐窗写出 + annotations/systems 收尾；review 仍增量重排。
    const CliRun v_full =
        run_cli(v_args(scratch / "v_full_dump", "measure", "full", "full", true, 2, false));
    INFO("V full dump err=" << v_full.err);
    REQUIRE(v_full.code == 0);
    const fs::path v_dump = scratch / "v_full_dump" / "out" / "dump" / "purify";
    for (int page = 1; page <= 5; ++page) {
        std::string name = "page_00" + std::to_string(page) + ".purified.png";
        CHECK(fs::is_regular_file(v_dump / name));
    }
    const auto v_annotations = common::parse_json_file(v_dump / "annotations.json");
    REQUIRE(v_annotations.ok());
    std::set<std::string> v_pages;
    for (const common::Json& item : v_annotations.value().at("items")) {
        v_pages.insert(item.at("image").get<std::string>());
    }
    CHECK(v_pages.size() == 5);
    CHECK(fs::is_regular_file(v_dump / "systems.json"));
    CHECK(fs::is_regular_file(v_dump / "report.json"));
    CHECK(fs::is_regular_file(scratch / "v_full_dump" / "review" / "V" / "hanabi" /
                              "page_001.measure.review.png"));
    CHECK_FALSE(fs::exists(scratch / "v_full_dump" / "review" / "V" / "hanabi" /
                           "page_003.measure.review.png"));
}
