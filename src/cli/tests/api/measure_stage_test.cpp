// A2：measure 阶段编排下沉后的 CLI 契约：CLI 只做事件/汇总映射，整格失败进事件与 dump，
// 不再静默丢格；staff 阶段多小节跳过与失败 warning 口径不变。
#include <chrono>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "cli.hpp"
#include "image.hpp"
#include "io.hpp"
#include "core/events.hpp"
#include "core/options.hpp"
#include "core/timing.hpp"
#include "pipeline/pipeline_stages.hpp"
#include "pipeline/staff_stage.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace fs = std::filesystem;

using aiaomr::test_support::find_event;
using aiaomr::test_support::make_image;
using aiaomr::test_support::parse_event_lines;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::StreamCapture;

namespace {

skeleton::MeasureCrop make_crop(int index) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.deg = 20.0f;
    crop.image = make_image(160, 120, 1, 245);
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
    ScratchDir dir("cli_measure_stage_tmp");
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
}

TEST_CASE("S29 read_staff_stage: 保留逐 kept staff 行（staff review 才能画非目标行）",
          "[cli][staff][rows]") {
    skeleton::MeasureCrop crop = make_crop(1);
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
    skeleton::SkeletonResult skeleton = make_skeleton({crop});
    skeleton.meta.target_track = "bass";

    const aiaomr::cli::StaffStageResult stage = aiaomr::cli::read_staff_stage(skeleton);
    REQUIRE_FALSE(stage.error.has_value());
    // 回归：staff 阶段曾丢弃 result.rows，staff review 只能画目标行。
    CHECK(stage.rows.size() == 2);
}

TEST_CASE("S32: --measure-index 在 --until measure 下也写单小节 staff review 图",
          "[cli][staff][review][measure-index]") {
    ScratchDir dir("cli_measure_index_tmp");
    StageFixture fixture(false, dir / "dump");
    fixture.run.json = false;
    fixture.run.until = "measure";
    fixture.run.review = true;
    fixture.run.review_group = "single";
    fixture.run.measure_index = 1;
    fixture.context.song = "song";
    fixture.context.review_root = dir / "review";
    fixture.context.skeleton = make_skeleton({make_crop(1)});
    const auto early = aiaomr::cli::run_staff_stage(fixture.context);
    REQUIRE_FALSE(early.has_value());
    // 回归：此前 --measure-index 只在 staff 为 final stage 时生效，--until measure 静默忽略。
    CHECK(fs::is_regular_file(dir / "review" / "single" / "song" / "measure_1.staff.review.png"));
}
