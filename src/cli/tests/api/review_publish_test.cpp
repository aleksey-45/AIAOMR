// A9：review 发布点（写/移动/索引失败可见、layer 真实 stage、review.render 计时来源）。
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "core/timing.hpp"
#include "pipeline/pipeline_stages.hpp"
#include "review/review_index.hpp"
#include "review/review_page.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;
namespace purify = aiaomr::purify;
namespace skeleton = aiaomr::skeleton;
namespace measure = aiaomr::measure;

namespace {

fs::path scratch_dir() {
    const fs::path dir = fs::current_path() / "cli_review_publish_tmp";
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir, ignored);
    return dir;
}

common::Image white_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * height * 3, 255);
    return image;
}

purify::PurifiedSet one_page_set() {
    purify::PurifiedSet set;
    purify::PurifiedPage page;
    page.index = 0;
    page.image = white_image(48, 32);
    page.source_id = "page_001.png";
    page.seams = {10};
    set.pages.push_back(std::move(page));
    set.report.cls = purify::PurifyClass::kP;
    return set;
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

std::vector<common::Json> parse_event_lines(const std::string& text) {
    std::vector<common::Json> events;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (line.find('{') == std::string::npos) {
            continue;
        }
        auto parsed = common::Json::parse(line);
        if (parsed.is_object()) {
            events.push_back(std::move(parsed));
        }
    }
    return events;
}

const common::Json* find_event(const std::vector<common::Json>& events, const std::string& name) {
    for (const common::Json& event : events) {
        if (event.value("event", "") == name) {
            return &event;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("A9: annotations 的 layer 用真实 stage（purify/skeleton/staff/measure）",
          "[cli][review][layer]") {
    CHECK(std::string(aiaomr::cli::review_stage_layer(aiaomr::cli::ReviewStage::kPurify)) ==
          "purify");
    CHECK(std::string(aiaomr::cli::review_stage_layer(aiaomr::cli::ReviewStage::kSkeleton)) ==
          "skeleton");
    CHECK(std::string(aiaomr::cli::review_stage_layer(aiaomr::cli::ReviewStage::kStaff)) ==
          "staff");
    CHECK(std::string(aiaomr::cli::review_stage_layer(aiaomr::cli::ReviewStage::kMeasure)) ==
          "measure");

    const fs::path base = scratch_dir() / "layers";
    const purify::PurifiedSet set = one_page_set();
    const std::pair<aiaomr::cli::ReviewStage, const char*> cases[] = {
        {aiaomr::cli::ReviewStage::kPurify, "purify"},
        {aiaomr::cli::ReviewStage::kSkeleton, "skeleton"},
        {aiaomr::cli::ReviewStage::kStaff, "staff"},
        {aiaomr::cli::ReviewStage::kMeasure, "measure"},
    };
    for (const auto& [stage, layer] : cases) {
        INFO(layer);
        const fs::path dir = base / layer;
        const auto written =
            aiaomr::cli::write_page_review(set, nullptr, nullptr, nullptr, stage, dir, 0);
        REQUIRE(written.ok());
        CHECK(written.value().pages == 1);
        CHECK(written.value().total_ms > 0.0);
        const fs::path png = dir / (std::string("page_001.") + layer + ".review.png");
        CHECK(fs::is_regular_file(png));
        const fs::path annotations =
            dir / "json" / (std::string("annotations.") + layer + ".review.json");
        REQUIRE(fs::is_regular_file(annotations));
        CHECK_FALSE(fs::exists(dir / "annotations.json"));
        const auto parsed = common::parse_json_file(annotations);
        REQUIRE(parsed.ok());
        CHECK(parsed.value()["layer"] == layer);
    }
}

TEST_CASE("A9: review 写失败可注入（目录被文件占用/单小节图写入失败）", "[cli][review][error]") {
    const fs::path root = scratch_dir() / "fault";
    fs::create_directories(root);
    const purify::PurifiedSet set = one_page_set();

    SECTION("页级 review 目录被同名文件占用") {
        const fs::path blocked = root / "blocked";
        {
            std::ofstream file(blocked);
        }
        const auto written = aiaomr::cli::write_page_review(
            set, nullptr, nullptr, nullptr, aiaomr::cli::ReviewStage::kPurify, blocked, 0);
        REQUIRE_FALSE(written.ok());
        CHECK(written.error().code == common::ErrorCode::kToolError);
        CHECK(fs::is_regular_file(blocked));
    }

    SECTION("单小节 review 目录被同名文件占用") {
        const fs::path blocked = root / "blocked_measure";
        {
            std::ofstream file(blocked);
        }
        skeleton::MeasureCrop crop;
        crop.index = 1;
        crop.image = white_image(32, 24);
        crop.deg = 10.0f;
        const measure::StaffSymbols symbols;
        const auto written = aiaomr::cli::write_single_measure_review(
            crop, symbols, blocked / "measure_1.staff.review.png");
        REQUIRE_FALSE(written.ok());
        CHECK(written.error().code == common::ErrorCode::kToolError);
    }

    SECTION("单小节 review 成功：只写 PNG，不产生平铺 annotations.json") {
        const fs::path dir = root / "single";
        fs::create_directories(dir);
        skeleton::MeasureCrop crop;
        crop.index = 1;
        crop.image = white_image(32, 24);
        crop.deg = 10.0f;
        const measure::StaffSymbols symbols;
        const auto written = aiaomr::cli::write_single_measure_review(
            crop, symbols, dir / "measure_1.staff.review.png");
        REQUIRE(written.ok());
        CHECK(written.value().pages == 1);
        CHECK(fs::is_regular_file(dir / "measure_1.staff.review.png"));
        CHECK_FALSE(fs::exists(dir / "annotations.json"));
    }
}

TEST_CASE("A9: --dump-level json 语义下 purify dump 不渲染、不写 PNG，JSON 保留",
          "[cli][review][dump]") {
    const fs::path root = scratch_dir() / "purify_dump";
    const purify::PurifiedSet set = one_page_set();
    // json 级：images=false, json=true -> 只写 annotations.json；full 级才出 purified.png。
    const auto json_only = purify::dump(set, common::DumpOptions{root / "json", false, true});
    REQUIRE(json_only.ok());
    CHECK_FALSE(fs::exists(root / "json" / "page_001.purified.png"));
    REQUIRE(fs::is_regular_file(root / "json" / "annotations.json"));
    const auto full = purify::dump(set, common::DumpOptions{root / "full", true, true});
    REQUIRE(full.ok());
    CHECK(fs::is_regular_file(root / "full" / "page_001.purified.png"));
    CHECK(fs::is_regular_file(root / "full" / "annotations.json"));
}

TEST_CASE("A9: dump 分级只影响整页图写出（json 两级都不写大图）", "[cli][review][dump]") {
    using aiaomr::cli::DumpLevel;
    using aiaomr::cli::RunOptions;
    RunOptions run;
    run.dump = true;
    run.dump_level = DumpLevel::kJson;
    CHECK_FALSE(aiaomr::cli::dump_page_images(run));
    CHECK_FALSE(aiaomr::cli::dump_crop_images(run));
    run.dump_level = DumpLevel::kCrops;
    CHECK_FALSE(aiaomr::cli::dump_page_images(run));
    CHECK(aiaomr::cli::dump_crop_images(run));
    run.dump_level = DumpLevel::kFull;
    CHECK(aiaomr::cli::dump_page_images(run));
    CHECK(aiaomr::cli::dump_crop_images(run));
    run.dump = false;
    run.dump_level = DumpLevel::kFull;
    CHECK_FALSE(aiaomr::cli::dump_page_images(run));
}

TEST_CASE("A9: update_review_index 成功追加 stage、失败返回错误", "[cli][review][index]") {
    using aiaomr::cli::RunOptions;
    const fs::path root = scratch_dir() / "index";
    fs::create_directories(root);
    RunOptions run;
    run.review_group = "single";
    run.review_name = "demo";
    run.review = true;

    REQUIRE(
        aiaomr::cli::update_review_index(root, run, "song_a", {"recognition", "purify", "skeleton"})
            .ok());
    REQUIRE(aiaomr::cli::update_review_index(root, run, "song_b",
                                             {"recognition", "purify", "skeleton", "measure"})
                .ok());
    const auto parsed = common::parse_json_file(root / "index.json");
    REQUIRE(parsed.ok());
    const auto& index = parsed.value();
    CHECK(index["schema_version"] == 1);
    REQUIRE(index["units"].size() == 2);
    CHECK(index["units"][0]["id"] == "song_a");
    CHECK(index["units"][0]["stages"].size() == 3);
    CHECK(index["units"][1]["id"] == "song_b");
    CHECK(index["units"][1]["stages"].size() == 4);

    SECTION("index.json 被目录占用时写失败可见") {
        const fs::path broken = scratch_dir() / "index_blocked";
        fs::create_directories(broken / "index.json");
        const auto failed =
            aiaomr::cli::update_review_index(broken, run, "song_a", {"recognition"});
        REQUIRE_FALSE(failed.ok());
        CHECK(failed.error().code == common::ErrorCode::kToolError);
    }
}

TEST_CASE("A9: review 失败进 review.write_failed/run.finished.review_errors 且退出码 2",
          "[cli][review][events]") {
    using namespace aiaomr::cli;
    RunOptions run;
    run.review = true;
    run.json = true;
    run.until = "measure";
    run.review_group = "single";
    const common::Json config = common::Json::object();

    SECTION("无失败：review.render 来自公开统计，exit 0") {
        StageTimings timings;
        PipelineContext context(run, config, common::Json::object(), timings,
                                std::chrono::steady_clock::now());
        context.review_stats.total_ms = 12.5;
        context.review_stats.pages = 2;
        int code = -1;
        std::string out;
        {
            StreamCapture capture;
            code = finish_event(context, common::Json{{"song", "s"}});
            out = capture.out.str();
        }
        CHECK(code == kExitCodeOk);
        const auto events = parse_event_lines(out);
        const common::Json* render = find_event(events, "review.render");
        REQUIRE(render != nullptr);
        CHECK((*render)["data"]["total_ms"] == 12.5);
        CHECK((*render)["data"]["pages"] == 2);
        const common::Json* finished = find_event(events, "run.finished");
        REQUIRE(finished != nullptr);
        CHECK((*finished)["data"]["review_render_ms"] == 12.5);
        CHECK((*finished)["data"]["review_render_pages"] == 2);
        REQUIRE((*finished)["data"]["review_errors"].is_array());
        CHECK((*finished)["data"]["review_errors"].empty());
    }

    SECTION("写失败：逐条 review.write_failed，收尾列出并且 exit 2") {
        StageTimings timings;
        PipelineContext context(run, config, common::Json::object(), timings,
                                std::chrono::steady_clock::now());
        int code = -1;
        std::string out;
        {
            StreamCapture capture;
            record_review_failure(context, "measure", "write", "cannot write review png");
            record_review_failure(context, "write", "copy", "cannot copy final gp5");
            code = finish_event(context, common::Json{{"song", "s"}});
            out = capture.out.str();
        }
        CHECK(code == kExitCodeWriteOrTool);
        const auto events = parse_event_lines(out);
        int failed_events = 0;
        for (const common::Json& event : events) {
            if (event.value("event", "") == "review.write_failed") {
                ++failed_events;
            }
        }
        CHECK(failed_events == 2);
        const common::Json* finished = find_event(events, "run.finished");
        REQUIRE(finished != nullptr);
        const auto& errors = (*finished)["data"]["review_errors"];
        REQUIRE(errors.is_array());
        REQUIRE(errors.size() == 2);
        CHECK(errors[0]["stage"] == "measure");
        CHECK(errors[0]["operation"] == "write");
        CHECK(errors[0]["message"] == "cannot write review png");
        CHECK(errors[1]["stage"] == "write");
        CHECK(errors[1]["operation"] == "copy");
    }

    SECTION("P0-10 回归：--no-review 即使有渲染统计也不发 review.render") {
        RunOptions quiet = run;
        quiet.review = false;
        StageTimings timings;
        PipelineContext context(quiet, config, common::Json::object(), timings,
                                std::chrono::steady_clock::now());
        context.review_stats.total_ms = 17.748;
        context.review_stats.pages = 1;
        int code = -1;
        std::string out;
        {
            StreamCapture capture;
            code = finish_event(context, common::Json{{"song", "s"}});
            out = capture.out.str();
        }
        CHECK(code == kExitCodeOk);
        const auto events = parse_event_lines(out);
        CHECK(find_event(events, "review.render") == nullptr);
        const common::Json* finished = find_event(events, "run.finished");
        REQUIRE(finished != nullptr);
        CHECK_FALSE((*finished)["data"].contains("review_render_ms"));
        CHECK_FALSE((*finished)["data"].contains("review_render_pages"));
    }
}
