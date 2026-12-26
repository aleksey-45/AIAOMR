// A9：review 发布点（写/移动/索引失败可见、layer 真实 stage、dump 分级）。
#include <filesystem>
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
