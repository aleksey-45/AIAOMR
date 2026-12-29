// A9：review 发布点（写/移动/索引失败可见、layer 真实 stage、dump 分级）。
#include <filesystem>
#include <span>
#include <string>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "image.hpp"
#include "io.hpp"
#include "core/options.hpp"
#include "pipeline/pipeline_stages.hpp"
#include "review/review_index.hpp"
#include "review/review_page.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;
namespace purify = aiaomr::purify;
namespace skeleton = aiaomr::skeleton;
namespace measure = aiaomr::measure;

using aiaomr::test_support::read_text;
using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::white_image;
using aiaomr::test_support::write_text;

namespace {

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

// 两页 P 的最小 review 数据：每页一格；第 1 格带 TAB 证据，第 2 格带 rest + courtesy 拍号，
// 用来覆盖按 page.index 归页与逐窗口 items 合并。
struct TwoPageReview {
    skeleton::SkeletonResult skeleton;
    measure::MeasureResult result;
    std::vector<measure::StaffSymbols> symbols;
};

TwoPageReview make_two_page_review() {
    TwoPageReview data;
    data.skeleton.meta.systems.resize(2);
    for (int index = 0; index < 2; ++index) {
        skeleton::SystemLayout& system = data.skeleton.meta.systems[index];
        system.index = index + 1;
        system.page = index;
        system.band = common::Rect{0, 0, 80, 40};
        system.deg = 10.0f;
        skeleton::MeasureCrop crop;
        crop.index = index + 1;
        crop.page = index;
        crop.system = index + 1;
        crop.box = common::Rect{0, 0, 80, 40};
        crop.deg = 10.0f;
        data.skeleton.measures.push_back(std::move(crop));
        measure::StaffSymbols symbols;
        symbols.index = index + 1;
        measure::NoteHead head;
        head.box = common::Rect{20 + index * 10, 10, 8, 6};
        symbols.noteheads.push_back(head);
        data.symbols.push_back(std::move(symbols));
    }
    skeleton::TimeSigEvent courtesy;
    courtesy.measure = 2;
    courtesy.page = 2;
    courtesy.system = 2;
    courtesy.box = common::Rect{60, 4, 12, 14};
    courtesy.beats = 3;
    courtesy.beat_type = 4;
    courtesy.source = skeleton::TimeSigSource::kCourtesy;
    data.skeleton.meta.time_sig_events.push_back(courtesy);
    measure::MeasureCell first;
    measure::MeasureData tab;
    tab.index = 1;
    measure::Evidence digit;
    digit.kind = "tab_digit";
    digit.box = common::Rect{4, 18, 8, 8};
    digit.label = "A:3";
    tab.evidence.push_back(digit);
    first.measure = std::move(tab);
    measure::MeasureCell second;
    measure::RestData rests;
    rests.index = 2;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kEighth;
    rest.box = common::Rect{30, 12, 8, 14};
    rest.confidence = 0.75;
    rests.rests.push_back(rest);
    second.rests = std::move(rests);
    data.result.cells = {std::move(first), std::move(second)};
    return data;
}

} // namespace

TEST_CASE("A9: review 写失败可注入（目录被文件占用/单小节图写入失败）", "[cli][review][error]") {
    ScratchDir root("cli_review_publish_tmp/fault");
    const purify::PurifiedSet set = one_page_set();

    SECTION("页级 review 目录被同名文件占用") {
        const fs::path blocked = root / "blocked";
        REQUIRE(write_text(blocked, ""));
        const auto written = aiaomr::cli::write_page_review(
            set, nullptr, nullptr, nullptr, nullptr, aiaomr::cli::ReviewStage::kPurify, blocked, 0);
        REQUIRE_FALSE(written.ok());
        CHECK(written.error().code == common::ErrorCode::kToolError);
        CHECK(fs::is_regular_file(blocked));
    }

    SECTION("单小节 review 目录被同名文件占用") {
        const fs::path blocked = root / "blocked_measure";
        REQUIRE(write_text(blocked, ""));
        skeleton::MeasureCrop crop;
        crop.index = 1;
        crop.deg = 10.0f;
        skeleton::MeasureCropImages images;
        images.image = white_image(32, 24);
        const measure::StaffSymbols symbols;
        const auto written = aiaomr::cli::write_single_measure_review(
            crop, images, symbols, blocked / "measure_1.staff.review.png");
        REQUIRE_FALSE(written.ok());
        CHECK(written.error().code == common::ErrorCode::kToolError);
    }

    SECTION("单小节 review 成功：只写 PNG，不产生平铺 annotations.json") {
        const fs::path dir = root / "single";
        fs::create_directories(dir);
        skeleton::MeasureCrop crop;
        crop.index = 1;
        crop.deg = 10.0f;
        skeleton::MeasureCropImages images;
        images.image = white_image(32, 24);
        const measure::StaffSymbols symbols;
        const auto written = aiaomr::cli::write_single_measure_review(
            crop, images, symbols, dir / "measure_1.staff.review.png");
        REQUIRE(written.ok());
        CHECK(written.value().pages == 1);
        CHECK(fs::is_regular_file(dir / "measure_1.staff.review.png"));
        CHECK_FALSE(fs::exists(dir / "annotations.json"));
    }
}

TEST_CASE("window review: 逐窗口合并 annotations 与整批字节相同", "[cli][review][window]") {
    ScratchDir root("cli_review_window_merge_tmp");
    purify::PurifiedSet two_pages;
    for (int index = 0; index < 2; ++index) {
        purify::PurifiedPage page;
        page.index = index;
        page.image = white_image(80, 60);
        page.source_id = "page_00" + std::to_string(index + 1) + ".png";
        page.seams = {10 + index};
        two_pages.pages.push_back(std::move(page));
    }
    two_pages.report.cls = purify::PurifyClass::kP;
    const TwoPageReview data = make_two_page_review();
    const fs::path relative = fs::path("json") / "annotations.measure.review.json";
    // stage_dir 取目录名：两跑用同名叶子目录，产物才逐字节可比。
    const fs::path batch_dir = root / "batch" / "unit";
    REQUIRE(aiaomr::cli::write_page_review(two_pages, &data.skeleton, &data.result, &data.symbols,
                                           nullptr, aiaomr::cli::ReviewStage::kMeasure, batch_dir,
                                           0)
                .ok());
    const auto window_at = [&](std::size_t offset) {
        aiaomr::cli::ReviewWindow window;
        window.pages = std::span<const purify::PurifiedPage>(two_pages.pages).subspan(offset, 1);
        window.report = &two_pages.report;
        window.meta = &data.skeleton.meta;
        window.measures =
            std::span<const skeleton::MeasureCrop>(data.skeleton.measures).subspan(offset, 1);
        window.cells = std::span<const measure::MeasureCell>(data.result.cells).subspan(offset, 1);
        window.symbols = std::span<const measure::StaffSymbols>(data.symbols).subspan(offset, 1);
        return window;
    };
    const fs::path window_dir = root / "window" / "unit";
    for (std::size_t offset = 0; offset < 2; ++offset) {
        REQUIRE(aiaomr::cli::write_review_window(window_at(offset),
                                                 aiaomr::cli::ReviewStage::kMeasure, window_dir, 0,
                                                 offset > 0)
                    .ok());
    }
    CHECK(read_text(batch_dir / relative) == read_text(window_dir / relative));
    CHECK(read_text(batch_dir / "page_001.measure.review.png") ==
          read_text(window_dir / "page_001.measure.review.png"));
    CHECK(read_text(batch_dir / "page_002.measure.review.png") ==
          read_text(window_dir / "page_002.measure.review.png"));
    CHECK_FALSE(fs::exists(window_dir / "annotations.json"));
    // review-level=minimal：第二窗 max_pages=1 不写页、不改 target。
    const fs::path minimal_dir = root / "minimal" / "unit";
    REQUIRE(aiaomr::cli::write_review_window(window_at(0), aiaomr::cli::ReviewStage::kMeasure,
                                             minimal_dir, 1, false)
                .ok());
    REQUIRE(aiaomr::cli::write_review_window(window_at(1), aiaomr::cli::ReviewStage::kMeasure,
                                             minimal_dir, 1, true)
                .ok());
    CHECK_FALSE(fs::exists(minimal_dir / "page_002.measure.review.png"));
    const auto minimal = common::parse_json_file(minimal_dir / relative);
    REQUIRE(minimal.ok());
    REQUIRE_FALSE(minimal.value().at("items").empty());
    for (const auto& item : minimal.value().at("items")) {
        CHECK(item.at("image") == "page_001.measure.review.png");
    }
}

TEST_CASE("review annotations: bbox 裁剪到画布且保留 reason", "[cli][review][annotations]") {
    ScratchDir dir("cli_review_bbox_clip_tmp");
    common::ReviewDoc doc;
    doc.layer = "measure";
    common::ReviewPage page;
    page.file = "page_001.measure.review.png";
    page.image = white_image(32, 24);
    page.draw_legend = false;
    page.items.push_back(common::ReviewItem{"measure", common::Rect{-4, -2, 10, 10}, "#40A9FF",
                                            "M1", std::nullopt, std::nullopt});
    page.items.push_back(common::ReviewItem{"abstain", common::Rect{28, 20, 10, 10}, "#FF3B30",
                                            "abstain glyph_unreadable", std::nullopt,
                                            std::string{"glyph_unreadable"}});
    doc.pages.push_back(std::move(page));
    REQUIRE(common::write_review(doc, dir).ok());
    const auto parsed = common::parse_json_file(dir / "annotations.json");
    REQUIRE(parsed.ok());
    const auto& items = parsed.value().at("items");
    REQUIRE(items.size() == 2);
    CHECK(items[0].at("bbox") == common::Json::array({0, 0, 6, 8}));
    CHECK(items[1].at("bbox") == common::Json::array({28, 20, 32, 24}));
    CHECK(items[1].at("label") == "abstain glyph_unreadable");
    CHECK(items[1].at("reason") == "glyph_unreadable");
}

TEST_CASE("A9: dump-level eval 只保留 JSON + measure crop", "[cli][dump]") {
    using aiaomr::cli::DumpLevel;
    using aiaomr::cli::RunOptions;
    CHECK(aiaomr::cli::parse_dump_level("eval") == DumpLevel::kEval);
    CHECK(std::string(aiaomr::cli::dump_level_name(DumpLevel::kEval)) == "eval");

    RunOptions run;
    run.dump = true;
    run.dump_level = DumpLevel::kEval;
    CHECK(aiaomr::cli::dump_crop_images(run));
    CHECK_FALSE(aiaomr::cli::dump_staff_tab_images(run));
    run.dump_level = DumpLevel::kCore;
    CHECK(aiaomr::cli::dump_staff_tab_images(run));
    run.dump_level = DumpLevel::kJson;
    CHECK_FALSE(aiaomr::cli::dump_crop_images(run));
}

TEST_CASE("A9: update_review_index 成功追加 stage、失败返回错误", "[cli][review][index]") {
    using aiaomr::cli::RunOptions;
    ScratchDir root("cli_review_publish_tmp/index");
    RunOptions run;
    run.review_group = "single";
    run.review_name = "demo";
    run.review = true;

    REQUIRE(aiaomr::cli::update_review_index(root, run, "song_a", "bass",
                                             {"recognition", "purify", "skeleton"})
                .ok());
    REQUIRE(aiaomr::cli::update_review_index(root, run, "song_b", "bass",
                                             {"recognition", "purify", "skeleton", "measure"})
                .ok());
    // 同 class 同 id 不同 instrument：三元键各占一条，不合并 stages。
    REQUIRE(aiaomr::cli::update_review_index(root, run, "song_a", "piano", {"recognition"}).ok());
    const auto parsed = common::parse_json_file(root / "index.json");
    REQUIRE(parsed.ok());
    const auto& index = parsed.value();
    CHECK(index["schema_version"] == 1);
    REQUIRE(index["units"].size() == 3);
    CHECK(index["units"][0]["id"] == "song_a");
    CHECK(index["units"][0]["instrument"] == "bass");
    CHECK(index["units"][0]["stages"].size() == 3);
    CHECK(index["units"][1]["id"] == "song_b");
    CHECK(index["units"][1]["stages"].size() == 4);
    CHECK(index["units"][2]["id"] == "song_a");
    CHECK(index["units"][2]["instrument"] == "piano");
    CHECK(index["units"][2]["stages"].size() == 1);

    SECTION("index.json 被目录占用时写失败可见") {
        ScratchDir broken("cli_review_publish_tmp/index_blocked");
        fs::create_directories(broken / "index.json");
        const auto failed =
            aiaomr::cli::update_review_index(broken, run, "song_a", "bass", {"recognition"});
        REQUIRE_FALSE(failed.ok());
        CHECK(failed.error().code == common::ErrorCode::kToolError);
    }
}
