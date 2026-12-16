// A2：measure 阶段编排下沉后的 CLI 契约：CLI 只做事件/汇总映射，整格失败进事件与 dump，
// 不再静默丢格；staff 阶段多小节跳过与失败 warning 口径不变。
#include <chrono>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "core/timing.hpp"
#include "pipeline/measure_cells.hpp"
#include "pipeline/pipeline_stages.hpp"
#include "pipeline/staff_stage.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace fs = std::filesystem;

namespace {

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

common::Image white_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(width) * height, 245);
    return image;
}

common::Image staff_image(int width, int height) {
    common::Image image = white_image(width, height);
    for (int line = 0; line < 5; ++line) {
        const int y = 10 + line * 20;
        for (int x = 0; x < width; ++x) {
            image.row(y)[x] = 30;
        }
    }
    return image;
}

skeleton::MeasureCrop make_crop(int index) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.deg = 20.0f;
    crop.image = white_image(160, 120);
    crop.tab_lines = {20.0f, 40.0f, 60.0f, 80.0f};
    crop.staff_lines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    return crop;
}

skeleton::SkeletonResult make_skeleton(std::vector<skeleton::MeasureCrop> crops) {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.measures = std::move(crops);
    return skeleton;
}

struct StageFixture {
    aiaomr::cli::RunOptions run;
    common::Json config = common::Json::object();
    aiaomr::cli::StageTimings timings;
    aiaomr::cli::PipelineContext context;
    StageFixture(bool dump, const fs::path& dump_root)
        : context(run, config, common::Json::object(), timings, std::chrono::steady_clock::now()) {
        run.json = true;
        run.until = "measure";
        run.dump = dump;
        run.review = false;
        context.song = "song";
        context.dump_root = dump_root;
    }
};

fs::path scratch_dir() {
    const fs::path dir = fs::current_path() / "cli_measure_stage_tmp";
    std::error_code error;
    fs::remove_all(dir, error);
    fs::create_directories(dir, error);
    return dir;
}

} // namespace

TEST_CASE("A2 run_measure_stage: 整格失败进 measure.done/run.finished 且旧汇总口径不变",
          "[cli][measure][cells][events]") {
    skeleton::MeasureCrop broken = make_crop(2);
    broken.tab_lines = {20.0f}; // 1 条线 → missing_tab_lines
    skeleton::MeasureCrop multi = make_crop(3);
    multi.multi_rest_count = 2;
    multi.image = {};
    multi.deg = 0.0f;
    multi.tab_lines.clear();
    multi.staff_lines.clear();
    StageFixture fixture(false, {});
    fixture.context.skeleton = make_skeleton({make_crop(1), std::move(broken), std::move(multi)});

    std::string out;
    std::string err;
    int code = -1;
    {
        StreamCapture capture;
        code = aiaomr::cli::run_measure_stage(fixture.context);
        out = capture.out.str();
        err = capture.err.str();
    }
    CHECK(code == aiaomr::cli::kExitCodeOk);
    // 失败项按旧格式映射到 stderr（stage=measure），不静默。
    CHECK(err.find("aiaomr: measure: cell 2: E_MEASURE_FAILED: ") != std::string::npos);
    CHECK(err.find("missing_tab_lines") != std::string::npos);

    const std::vector<common::Json> events = parse_event_lines(out);
    const common::Json* done = find_event(events, "measure.done");
    REQUIRE(done != nullptr);
    const common::Json& data = (*done)["data"];
    CHECK(data.at("cells").get<int>() == 2); // 成功格 1 + 多小节格 3；失败格 2 不计
    CHECK(data.at("columns").get<int>() == 0);
    CHECK(data.at("notes").get<int>() == 0);
    CHECK(data.at("rests").get<int>() == 0);
    CHECK(data.at("abstained").get<int>() == 1);
    CHECK(data.at("failures").get<int>() == 1);
    CHECK(data.at("audit_skipped") == true);
    CHECK(data.at("audit_warnings").get<int>() == 1); // 多小节格 audit_skipped_multi_rest
    REQUIRE(data.contains("cell_failures"));
    REQUIRE(data.at("cell_failures").size() == 1);
    const common::Json& failure = data.at("cell_failures").at(0);
    CHECK(failure.at("index").get<int>() == 2);
    CHECK(failure.at("stage") == "measure");
    CHECK(failure.at("code") == "E_MEASURE_FAILED");
    CHECK(failure.at("message").get<std::string>().find("missing_tab_lines") != std::string::npos);

    const common::Json* finished = find_event(events, "run.finished");
    REQUIRE(finished != nullptr);
    const common::Json& final_data = (*finished)["data"];
    CHECK(final_data.at("song") == "song");
    CHECK(final_data.at("until") == "measure");
    CHECK(final_data.at("cells").get<int>() == 2);
    CHECK(final_data.at("failures").get<int>() == 1);
    CHECK(final_data.at("cell_failures") == data.at("cell_failures"));
    // 逐格耗时只统计真正读图的格子：格 1 与失败格 2（读了才失败）；多小节格 3 不读。
    CHECK(final_data.at("measure_cell_ms").at("count").get<int>() == 2);
}

TEST_CASE("A2 run_measure_stage: --dump 时 audit 执行且 measure.json 写 cell_failures",
          "[cli][measure][cells][dump]") {
    const fs::path dir = scratch_dir();
    skeleton::MeasureCrop broken = make_crop(2);
    broken.tab_lines = {20.0f};
    StageFixture fixture(true, dir / "dump");
    fixture.context.skeleton = make_skeleton({make_crop(1), std::move(broken)});
    std::string out;
    std::string err;
    int code = -1;
    {
        StreamCapture capture;
        code = aiaomr::cli::run_measure_stage(fixture.context);
        out = capture.out.str();
        err = capture.err.str();
    }
    CHECK(code == aiaomr::cli::kExitCodeOk);
    CHECK(err.find("aiaomr: measure: cell 2: E_MEASURE_FAILED: ") != std::string::npos);

    const std::vector<common::Json> events = parse_event_lines(out);
    const common::Json* done = find_event(events, "measure.done");
    REQUIRE(done != nullptr);
    const common::Json& data = (*done)["data"];
    CHECK(data.at("audit_skipped") == false);
    CHECK(data.at("failures").get<int>() == 1);
    REQUIRE(data.at("cell_failures").size() == 1);

    const auto measure_json = common::parse_json_file(dir / "dump" / "measure" / "measure.json");
    REQUIRE(measure_json.ok());
    const common::Json& dumped = measure_json.value();
    CHECK(dumped.at("summary").at("cells").get<int>() == 1);
    REQUIRE(dumped.at("measures").size() == 1);
    CHECK(dumped.at("measures").at(0).at("index").get<int>() == 1);
    REQUIRE(dumped.at("cell_failures").size() == 1);
    CHECK(dumped.at("cell_failures").at(0).at("index").get<int>() == 2);
    CHECK(dumped.at("cell_failures").at(0).at("code") == "E_MEASURE_FAILED");

    const auto audit_json = common::parse_json_file(dir / "dump" / "measure" / "audit.json");
    REQUIRE(audit_json.ok());
    // 失败格未到 audit，不产生 audit cell；成功格已执行 audit。
    REQUIRE(audit_json.value().at("cells").size() == 1);
    CHECK(audit_json.value().at("cells").at(0).at("index").get<int>() == 1);
    const auto rests_json = common::parse_json_file(dir / "dump" / "measure" / "rests.json");
    REQUIRE(rests_json.ok());
    CHECK(rests_json.value().at("summary").at("cells").get<int>() == 1);

    std::error_code error;
    fs::remove_all(dir, error);
}

TEST_CASE("A2 run_measure_stage: 全部整格失败仍 exit 1 且失败原因写 stderr",
          "[cli][measure][cells][failure]") {
    skeleton::MeasureCrop broken = make_crop(1);
    broken.tab_lines = {20.0f};
    StageFixture fixture(false, {});
    fixture.context.skeleton = make_skeleton({std::move(broken)});
    std::string out;
    std::string err;
    int code = -1;
    {
        StreamCapture capture;
        code = aiaomr::cli::run_measure_stage(fixture.context);
        out = capture.out.str();
        err = capture.err.str();
    }
    CHECK(code == aiaomr::cli::kExitCodeRuntime);
    CHECK(err.find("aiaomr: measure: cell 1: E_MEASURE_FAILED: ") != std::string::npos);
    const std::vector<common::Json> events = parse_event_lines(out);
    CHECK(find_event(events, "measure.done") == nullptr);
    const common::Json* failed = find_event(events, "run.failed");
    REQUIRE(failed != nullptr);
    CHECK((*failed)["data"]["code"] == "E_MEASURE_FAILED");
    // 全格失败时事件 message 也带逐格失败项/原因，不只通用文案。
    CHECK((*failed)["data"]["message"].get<std::string>().find("missing_tab_lines") !=
          std::string::npos);
    CHECK((*failed)["data"]["message"].get<std::string>().find("cell 1") != std::string::npos);
}

TEST_CASE("A2 read_staff_stage: 多小节跳过、失败 warning+stderr、耗时按格序",
          "[cli][staff][cells]") {
    skeleton::MeasureCrop multi = make_crop(1);
    multi.multi_rest_count = 2;
    multi.image = {};
    multi.deg = 0.0f;
    multi.tab_lines.clear();
    multi.staff_lines.clear();
    skeleton::MeasureCrop broken = make_crop(2);
    broken.deg = 0.0f;
    skeleton::MeasureCrop good = make_crop(3);
    good.image = staff_image(160, 120);
    good.tab_lines.clear();
    good.staff_lines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
    const skeleton::SkeletonResult skeleton =
        make_skeleton({std::move(multi), std::move(broken), std::move(good)});

    aiaomr::cli::StaffStageResult stage;
    std::string err;
    {
        StreamCapture capture;
        stage = aiaomr::cli::read_staff_stage(skeleton);
        err = capture.err.str();
    }
    CHECK_FALSE(stage.error.has_value());
    REQUIRE(stage.symbols.size() == 3);
    CHECK(stage.symbols[0].index == 1);
    CHECK(stage.symbols[0].noteheads.empty());
    CHECK(stage.symbols[0].warnings.empty());
    CHECK(stage.symbols[1].index == 2);
    REQUIRE(stage.symbols[1].warnings.size() == 1);
    CHECK(stage.symbols[1].warnings[0].code == "staff_symbols_failed");
    CHECK(stage.symbols[2].index == 3);
    CHECK(stage.cell_ms.size() == 2); // 多小节不记耗时；失败与成功都读图
    CHECK(err.find("aiaomr: staff: cell 2: E_MEASURE_FAILED: ") != std::string::npos);
    CHECK(err.find("invalid deg") != std::string::npos);
}

TEST_CASE("A12-2 read_staff_stage: CLI 只传 skeleton+cell inputs，view-only 字段无影响",
          "[cli][staff][seam]") {
    skeleton::MeasureCrop clean = make_crop(1);
    clean.image = staff_image(160, 120);
    clean.tab_lines.clear();
    clean.staff_lines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
    skeleton::MeasureCrop viewed = clean;
    viewed.page = 4;
    viewed.system = 3;
    viewed.printed = 77;
    viewed.header_clipped = true;
    viewed.tab_box = common::Rect{3, 5, 91, 47};
    const skeleton::SkeletonResult clean_skeleton = make_skeleton({clean});
    const skeleton::SkeletonResult viewed_skeleton = make_skeleton({viewed});

    aiaomr::cli::StaffStageResult clean_stage;
    aiaomr::cli::StaffStageResult viewed_stage;
    {
        StreamCapture capture;
        clean_stage = aiaomr::cli::read_staff_stage(clean_skeleton);
        viewed_stage = aiaomr::cli::read_staff_stage(viewed_skeleton);
    }
    REQUIRE_FALSE(clean_stage.error.has_value());
    REQUIRE_FALSE(viewed_stage.error.has_value());
    REQUIRE(clean_stage.symbols.size() == 1);
    REQUIRE(viewed_stage.symbols.size() == 1);
    CHECK(common::write_json_string(measure::to_json(clean_stage.symbols.front())) ==
          common::write_json_string(measure::to_json(viewed_stage.symbols.front())));

    // CLI 阶段与直接阶段编排同源：read_staff_cells 内部把 skeleton 投影成
    // MeasureInput/MeasureNeighbor；CLI 只投影 cell inputs 与失败/耗时映射。
    const std::vector<measure::MeasureCellInput> inputs = {
        aiaomr::cli::measure_cell_inputs(clean_skeleton).front()};
    const auto direct = measure::read_staff_cells(clean_skeleton, inputs);
    REQUIRE(direct.ok());
    REQUIRE(direct.value().symbols.size() == 1);
    CHECK(common::write_json_string(measure::to_json(clean_stage.symbols.front())) ==
          common::write_json_string(measure::to_json(direct.value().symbols.front())));
}
