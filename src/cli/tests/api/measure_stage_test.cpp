// 窗口化 measure 阶段：CLI 只投影本窗口 cell inputs + 映射失败；整曲摘要/事件/落盘口径不变。
// 覆盖 P 逐页窗口融合的 --until measure 事件顺序、落盘/单格 review，以及 K=1 与 K=2 的产物等价。
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "cli.hpp"
#include "image.hpp"
#include "io.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "pipeline/measure_cells.hpp"
#include "pipeline/staff_stage.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace measure = aiaomr::measure;
namespace fs = std::filesystem;

using aiaomr::test_support::blank_rgb;
using aiaomr::test_support::CwdGuard;
using aiaomr::test_support::find_event;
using aiaomr::test_support::make_image;
using aiaomr::test_support::paint_line;
using aiaomr::test_support::parse_event_lines;
using aiaomr::test_support::read_bytes;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::StreamCapture;

namespace {

skeleton::MeasureCrop make_crop(int index) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.deg = 20.0f;
    crop.tab_lines = {20.0f, 40.0f, 60.0f, 80.0f};
    crop.staff_lines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    return crop;
}

skeleton::MeasureCropWindow make_failure_window(bool with_multi_rest) {
    skeleton::MeasureCropWindow window;
    skeleton::MeasureCrop broken = make_crop(2);
    broken.tab_lines = {20.0f}; // 1 条线 → missing_tab_lines
    window.measures = {make_crop(1), std::move(broken)};
    window.images.resize(window.measures.size());
    window.images[0].image = make_image(160, 120, 1, 245);
    window.images[1].image = make_image(160, 120, 1, 245);
    if (with_multi_rest) {
        skeleton::MeasureCrop multi = make_crop(3);
        multi.multi_rest_count = 2;
        multi.deg = 0.0f;
        multi.tab_lines.clear();
        multi.staff_lines.clear();
        window.measures.push_back(std::move(multi));
        window.images.emplace_back(); // 多小节格不读图
    }
    return window;
}

skeleton::ScoreMeta make_meta() {
    skeleton::ScoreMeta meta;
    meta.string_count = 4;
    return meta;
}

// 与 purify 系统行单测同构的 P 合成页：400×500，staff 5 线（60..140，线距 20）、TAB 4 线
// （230..320，弦距 30）；--rows staff,tab 严格配对，--class P 跳过 AI。
constexpr int kPageWidth = 400;
constexpr int kPageHeight = 500;
constexpr uint8_t kInk = 30;

common::Image make_score_page() {
    common::Image image = blank_rgb(kPageWidth, kPageHeight);
    for (int line = 0; line < 5; ++line) {
        paint_line(image, 60 + line * 20, kInk, 2);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(image, 230 + line * 30, kInk, 2);
    }
    return image;
}

fs::path repo_root() {
    return fs::path(AIAOMR_CONFIGS_DIR).parent_path();
}

struct CliRun {
    int code{0};
    std::string out;
    std::string err;
};

// 走真实 run_cli：P 类 + 2 页合成输入 + --until measure --dump --dump-level eval
// --review --review-level full --measure-index 1（窗口融合/逐窗 review/单格 review 全开）。
CliRun run_measure_probe(const fs::path& scratch, const std::string& name,
                         const std::vector<std::string>& extra_args) {
    const fs::path out = scratch / name / "out";
    const fs::path review = scratch / name / "review";
    std::vector<std::string> args{"aiaomr",
                                  "run",
                                  "--input",
                                  (scratch / "page_1.png").string(),
                                  (scratch / "page_2.png").string(),
                                  "--out",
                                  out.string(),
                                  "--song",
                                  "probe",
                                  "--class",
                                  "P",
                                  "--rows",
                                  "staff,tab",
                                  "--until",
                                  "measure",
                                  "--dump",
                                  "--dump-level",
                                  "eval",
                                  "--review",
                                  "--review-root",
                                  review.string(),
                                  "--review-group",
                                  "P",
                                  "--review-level",
                                  "full",
                                  "--measure-index",
                                  "1",
                                  "--json"};
    args.insert(args.end(), extra_args.begin(), extra_args.end());
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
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

// 目录下全部普通文件的相对路径（generic 形式，升序）。
std::set<std::string> tree_files(const fs::path& root) {
    std::set<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file()) {
            files.insert(fs::relative(entry.path(), root).generic_string());
        }
    }
    return files;
}

void check_same_tree(const fs::path& left, const fs::path& right,
                     const std::set<std::string>& skip = {}) {
    const std::set<std::string> left_files = tree_files(left);
    const std::set<std::string> right_files = tree_files(right);
    std::set<std::string> left_kept;
    std::set<std::string> right_kept;
    for (const std::string& file : left_files) {
        if (skip.count(file) == 0) {
            left_kept.insert(file);
        }
    }
    for (const std::string& file : right_files) {
        if (skip.count(file) == 0) {
            right_kept.insert(file);
        }
    }
    CHECK(left_kept == right_kept);
    for (const std::string& file : left_kept) {
        if (right_kept.count(file) == 0) {
            continue;
        }
        INFO("file: " << file);
        CHECK(read_bytes(left / file) == read_bytes(right / file));
    }
}

} // namespace

TEST_CASE("A2 窗口 measure 编排：整格失败/多小节口径、stderr 映射与 dump 不变",
          "[cli][measure][cells][events]") {
    const skeleton::ScoreMeta meta = make_meta();
    SECTION("无 audit：失败项/摘要口径与旧整批一致") {
        skeleton::MeasureCropWindow window = make_failure_window(true);
        measure::MeasureCellsOptions options;
        options.run_audit = false;
        std::optional<measure::MeasureResult> read;
        std::string err;
        {
            StreamCapture capture;
            read = aiaomr::cli::read_measure_stage_cells(meta, window, options, {}).take();
            err = capture.err.str();
        }
        REQUIRE(read.has_value());
        const measure::MeasureResult& result = *read;
        // 失败项按旧格式映射到 stderr（stage=measure），不静默。
        CHECK(err.find("aiaomr: measure: cell 2: E_MEASURE_FAILED: ") != std::string::npos);
        CHECK(err.find("missing_tab_lines") != std::string::npos);
        const measure::MeasureSummary counts = measure::summarize(result);
        CHECK(counts.cells == 2); // 成功格 1 + 多小节格 3；失败格 2 不计
        CHECK(counts.columns == 0);
        CHECK(counts.notes == 0);
        CHECK(counts.rests == 0);
        CHECK(counts.abstained == 1);
        CHECK(counts.failures == 1);
        CHECK(counts.audit_warnings == 1); // 多小节格 audit_skipped_multi_rest
        const common::Json failures = measure::cell_failures_json(result);
        REQUIRE(failures.size() == 1);
        const common::Json& failure = failures.at(0);
        CHECK(failure.at("index").get<int>() == 2);
        CHECK(failure.at("stage") == "measure");
        CHECK(failure.at("code") == "E_MEASURE_FAILED");
        CHECK(failure.at("message").get<std::string>().find("missing_tab_lines") !=
              std::string::npos);
    }
    SECTION("--dump：audit 执行且 measure.json 写 cell_failures") {
        ScratchDir dir("cli_measure_stage_tmp");
        skeleton::MeasureCropWindow window = make_failure_window(false);
        measure::MeasureCellsOptions options;
        options.run_audit = true;
        std::optional<measure::MeasureResult> read;
        std::string err;
        {
            StreamCapture capture;
            read = aiaomr::cli::read_measure_stage_cells(meta, window, options, {}).take();
            err = capture.err.str();
        }
        REQUIRE(read.has_value());
        CHECK(err.find("aiaomr: measure: cell 2: E_MEASURE_FAILED: ") != std::string::npos);
        const measure::MeasureResult& result = *read;
        const fs::path stage = dir / "dump" / "measure";
        const common::DumpOptions dump_options{stage, false, true};
        REQUIRE(measure::dump(result, dump_options).ok());
        REQUIRE(measure::dump_rests(result, dump_options, "with_templates").ok());
        REQUIRE(measure::dump_audits(result, dump_options).ok());

        const auto measure_json = common::parse_json_file(stage / "measure.json");
        REQUIRE(measure_json.ok());
        const common::Json& dumped = measure_json.value();
        CHECK(dumped.at("summary").at("cells").get<int>() == 1);
        REQUIRE(dumped.at("measures").size() == 1);
        CHECK(dumped.at("measures").at(0).at("index").get<int>() == 1);
        REQUIRE(dumped.at("cell_failures").size() == 1);
        CHECK(dumped.at("cell_failures").at(0).at("index").get<int>() == 2);
        CHECK(dumped.at("cell_failures").at(0).at("code") == "E_MEASURE_FAILED");

        const auto audit_json = common::parse_json_file(stage / "audit.json");
        REQUIRE(audit_json.ok());
        // 失败格未到 audit，不产生 audit cell；成功格有 audit 条目。
        REQUIRE(audit_json.value().at("cells").size() == 1);
        CHECK(audit_json.value().at("cells").at(0).at("index").get<int>() == 1);
        const auto rests_json = common::parse_json_file(stage / "rests.json");
        REQUIRE(rests_json.ok());
        CHECK(rests_json.value().at("summary").at("cells").get<int>() == 1);
    }
}

TEST_CASE("S29 read_staff_stage: 窗口读保留逐 kept staff 行（staff review 才能画非目标行）",
          "[cli][staff][rows]") {
    skeleton::MeasureCrop crop = make_crop(1);
    const common::Image crop_image = make_image(160, 120, 1, 245);
    skeleton::MeasureRow other;
    other.kind = skeleton::RowKind::kStaff;
    other.lines = crop.staff_lines;
    other.local_box = common::Rect{0, 0, 160, 60};
    other.box = common::Rect{0, 0, 160, 60};
    other.target = false;
    other.row_index = 0;
    other.track = "vocal";
    skeleton::MeasureRow target;
    target.kind = skeleton::RowKind::kStaff;
    target.lines = crop.staff_lines;
    target.local_box = common::Rect{0, 60, 160, 60};
    target.box = common::Rect{0, 60, 160, 60};
    target.target = true;
    target.row_index = 1;
    target.track = "bass";
    crop.rows = {other, target};
    crop.staff_local_box = target.local_box;
    skeleton::ScoreMeta meta;
    meta.string_count = 4;
    meta.target_track = "bass";
    skeleton::MeasureCropWindow window;
    window.measures = {crop};
    window.images.resize(1);
    window.images[0].image = crop_image;

    const aiaomr::cli::StaffStageResult stage = aiaomr::cli::read_staff_stage(meta, window);
    REQUIRE_FALSE(stage.error.has_value());
    // 回归：staff 阶段曾丢弃 result.rows，staff review 只能画目标行。
    CHECK(stage.rows.size() == 2);
}

TEST_CASE("P 页窗口融合：--until measure 事件顺序/产物与 K=1 等价",
          "[cli][window][measure][events][review]") {
    ScratchDir scratch(repo_root() / "build" / "tmp" / "cli_p_window_probe");
    REQUIRE(common::encode_png(make_score_page(), scratch / "page_1.png").ok());
    REQUIRE(common::encode_png(make_score_page(), scratch / "page_2.png").ok());

    const CliRun k2 = run_measure_probe(scratch, "k2", {});
    REQUIRE(k2.code == 0);
    const std::vector<common::Json> events = parse_event_lines(k2.out);
    std::vector<std::string> names;
    names.reserve(events.size());
    for (const common::Json& event : events) {
        names.push_back(event.value("event", ""));
    }
    const std::vector<std::string> expected{"run.started",   "recognition.done", "recognition.done",
                                            "purify.done",   "skeleton.started", "skeleton.done",
                                            "staff.done",    "measure.started",  "measure.done",
                                            "review.render", "run.finished"};
    CHECK(names == expected);
    const common::Json* done = find_event(events, "measure.done");
    REQUIRE(done != nullptr);
    const common::Json& data = (*done)["data"];
    CHECK(data.at("cells").get<int>() == 2);
    CHECK(data.at("columns").get<int>() == 0);
    CHECK(data.at("notes").get<int>() == 0);
    CHECK(data.at("rests").get<int>() == 0);
    CHECK(data.at("abstained").get<int>() == 0);
    CHECK(data.at("failures").get<int>() == 0);
    CHECK(data.at("audit_skipped") == false);
    CHECK(data.at("audit_warnings").get<int>() == 2);
    const common::Json* finished = find_event(events, "run.finished");
    REQUIRE(finished != nullptr);
    const common::Json& final_data = (*finished)["data"];
    CHECK(final_data.at("song") == "probe");
    CHECK(final_data.at("until") == "measure");
    CHECK(final_data.at("cells").get<int>() == 2);
    CHECK(final_data.at("measure_cell_ms").at("count").get<int>() == 2);
    CHECK(final_data.at("review_errors").empty());

    // 落盘：dump 各层 + 逐窗 review（页图 / 合并 annotations / 单小节 staff review / index）。
    const fs::path out = scratch / "k2" / "out";
    CHECK(fs::is_regular_file(out / "dump" / "measure" / "measure.json"));
    CHECK(fs::is_regular_file(out / "dump" / "measure" / "rests.json"));
    CHECK(fs::is_regular_file(out / "dump" / "measure" / "audit.json"));
    CHECK(fs::is_regular_file(out / "dump" / "purify" / "annotations.json"));
    CHECK(fs::is_regular_file(out / "dump" / "purify" / "systems.json"));
    CHECK(fs::is_regular_file(out / "dump" / "skeleton" / "skeleton.json"));
    CHECK(fs::is_regular_file(out / "dump" / "skeleton" / "measure_1.crop.png"));
    CHECK(fs::is_regular_file(out / "dump" / "skeleton" / "measure_2.crop.png"));
    CHECK(fs::is_regular_file(out / "dump" / "staff" / "staff.json"));
    const fs::path review = scratch / "k2" / "review";
    CHECK(fs::is_regular_file(review / "P" / "probe" / "page_001.measure.review.png"));
    CHECK(fs::is_regular_file(review / "P" / "probe" / "page_002.measure.review.png"));
    CHECK(fs::is_regular_file(review / "P" / "probe" / "measure_1.staff.review.png"));
    CHECK(fs::is_regular_file(review / "P" / "index.json"));
    const fs::path annotations_path =
        review / "P" / "probe" / "json" / "annotations.measure.review.json";
    CHECK(fs::is_regular_file(annotations_path));
    const auto annotations = common::parse_json_file(annotations_path);
    REQUIRE(annotations.ok());
    std::set<std::string> annotation_pages;
    for (const common::Json& item : annotations.value().at("items")) {
        annotation_pages.insert(item.at("image").get<std::string>());
    }
    // 两页都要出现在合并后的 annotations 里（窗口追加不丢页）。
    CHECK(annotation_pages.count("page_001.measure.review.png") == 1);
    CHECK(annotation_pages.count("page_002.measure.review.png") == 1);

    // K=1：2 页 = 2 个窗口（逐窗追加 annotations + 各窗释放页图）；产物与 K=2 逐字节一致。
    const CliRun k1 = run_measure_probe(scratch, "k1", {"--window-pages", "1"});
    REQUIRE(k1.code == 0);
    const std::vector<common::Json> k1_events = parse_event_lines(k1.out);
    std::vector<std::string> k1_names;
    for (const common::Json& event : k1_events) {
        k1_names.push_back(event.value("event", ""));
    }
    CHECK(k1_names == expected);
    CHECK(k1.err == k2.err);
    check_same_tree(scratch / "k2" / "review", scratch / "k1" / "review");
    // purify report 的 duration_ms 是唯一允许不同的 dump 字段。
    check_same_tree(scratch / "k2" / "out", scratch / "k1" / "out", {"dump/purify/report.json"});
}
