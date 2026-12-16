#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"

// A3：P/V/S 类画像回到 purify（resolve_for_class）；显式用户配置（--config 叠加层）优先于
// 类画像，类画像只补默认值（显式用户配置 > 类画像 > 默认）。
namespace {

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
using aiaomr::recognition::InputClass;

std::filesystem::path repo_root() {
    const std::filesystem::path fixtures = std::filesystem::path(AIAOMR_TEST_FIXTURES_DIR);
    return fixtures.parent_path().parent_path().parent_path().parent_path();
}

common::Json default_config() {
    auto loaded = common::load_config(repo_root() / "configs" / "purify.toml");
    REQUIRE(loaded.ok());
    return loaded.take();
}

purify::PurifyOptions resolve_defaults(InputClass cls, const common::Json& explicit_config) {
    auto loaded = purify::load_options(default_config());
    REQUIRE(loaded.ok());
    return purify::resolve_for_class(loaded.take(), cls, explicit_config);
}

} // namespace

TEST_CASE("A3 purify: P/V/S 类画像从默认配置补齐", "[purify][config][class-profile]") {
    struct Case {
        InputClass cls;
        const char* name;
        bool enable_denoise;
        double min_deskew_deg;
        int side;
        bool video_stitch;
    };
    const Case cases[] = {
        {InputClass::kP, "P", false, 2.0, 8192, false},
        {InputClass::kV, "V", true, 0.5, 5120, true},
        {InputClass::kS, "S", true, 0.5, 5120, false},
    };
    for (const Case& item : cases) {
        INFO(item.name);
        const purify::PurifyOptions options = resolve_defaults(item.cls, common::Json::object());
        CHECK(options.enable_denoise == item.enable_denoise);
        CHECK(options.min_deskew_deg == Catch::Approx(item.min_deskew_deg));
        CHECK(options.input_max_side_px == item.side);
        CHECK(options.page_max_side_px == item.side);
        CHECK(options.stitch_gaps == item.video_stitch);
        CHECK(options.clean_video_ui == item.video_stitch);
        CHECK(options.system_stitch == item.video_stitch);
        // 非类画像字段保持仓库默认/配置值。
        CHECK(options.enable_deskew);
        CHECK(options.max_deskew_deg == Catch::Approx(5.0));
        CHECK(options.min_overlap == Catch::Approx(0.05));
        CHECK(options.content_margin == Catch::Approx(0.01));
        CHECK(options.min_staff_spacing_px == Catch::Approx(20.0));
        CHECK(options.max_staff_spacing_px == Catch::Approx(30.0));
        CHECK(options.stitch_domain == purify::StitchDomain::kOrderedSequence);
        CHECK(options.detect_systems);
        CHECK_FALSE(options.restack);
        CHECK_FALSE(options.keep_page_mask);
    }
}

TEST_CASE("A3 purify: 显式用户配置优先于 P 类画像", "[purify][config][class-profile]") {
    const common::Json cfg_a = common::Json::parse(R"({"purify": {
        "clean": {"enable_denoise": true}, "deskew": {"min_deskew_deg": 0.5}}})");
    const common::Json cfg_b = common::Json::parse(R"({"purify": {
        "clean": {"enable_denoise": false}, "deskew": {"min_deskew_deg": 4.0}}})");
    const common::Json flat =
        common::Json::parse(R"({"purify": {"enable_denoise": true, "min_deskew_deg": 0.5}})");

    SECTION("cfgA：与默认值相同的显式值仍优先于类画像") {
        const purify::PurifyOptions options = resolve_defaults(InputClass::kP, cfg_a);
        CHECK(options.enable_denoise);
        CHECK(options.min_deskew_deg == Catch::Approx(0.5));
        CHECK(options.input_max_side_px == 8192);
    }
    SECTION("cfgB：显式关闭去噪/提高去斜门") {
        const purify::PurifyOptions options = resolve_defaults(InputClass::kP, cfg_b);
        CHECK_FALSE(options.enable_denoise);
        CHECK(options.min_deskew_deg == Catch::Approx(4.0));
    }
    SECTION("旧扁平显式键同样优先") {
        const purify::PurifyOptions options = resolve_defaults(InputClass::kP, flat);
        CHECK(options.enable_denoise);
        CHECK(options.min_deskew_deg == Catch::Approx(0.5));
    }
    SECTION("只显式给一个键：其余键仍取类画像") {
        const common::Json denoise_only =
            common::Json::parse(R"({"purify": {"clean": {"enable_denoise": true}}})");
        const purify::PurifyOptions a = resolve_defaults(InputClass::kP, denoise_only);
        CHECK(a.enable_denoise);
        CHECK(a.min_deskew_deg == Catch::Approx(2.0));

        const common::Json deskew_only =
            common::Json::parse(R"({"purify": {"deskew": {"min_deskew_deg": 1.5}}})");
        const purify::PurifyOptions b = resolve_defaults(InputClass::kP, deskew_only);
        CHECK_FALSE(b.enable_denoise);
        CHECK(b.min_deskew_deg == Catch::Approx(1.5));
    }
    SECTION("显式无关键不关闭类画像") {
        const common::Json unrelated =
            common::Json::parse(R"({"purify": {"clean": {"content_margin": 0.02}}})");
        const purify::PurifyOptions options = resolve_defaults(InputClass::kP, unrelated);
        CHECK_FALSE(options.enable_denoise);
        CHECK(options.min_deskew_deg == Catch::Approx(2.0));
        CHECK(options.content_margin == Catch::Approx(0.01));
    }
    SECTION("P 的显式配置不影响 V/S 类画像") {
        const purify::PurifyOptions v = resolve_defaults(InputClass::kV, cfg_a);
        CHECK(v.enable_denoise);
        CHECK(v.min_deskew_deg == Catch::Approx(0.5));
        CHECK(v.stitch_gaps);
        CHECK(v.clean_video_ui);
        CHECK(v.system_stitch);
        CHECK(v.input_max_side_px == 5120);
    }
}

TEST_CASE("A3 purify: resolve_for_class 只补未显式给出的值", "[purify][config][class-profile]") {
    auto loaded = purify::load_options(default_config());
    REQUIRE(loaded.ok());
    purify::PurifyOptions options = loaded.take();
    // 调用方（CLI flag/直接 API）已显式设置的值不被类画像覆盖。
    options.input_max_side_px = 4000;
    options.page_max_side_px = 6000;
    options.detect_systems = false;
    options.restack = true;
    options.stitch_domain = purify::StitchDomain::kVideoRow;
    options.keep_page_mask = true;

    const purify::PurifyOptions resolved =
        purify::resolve_for_class(options, InputClass::kP, common::Json::object());
    CHECK(resolved.input_max_side_px == 4000);
    CHECK(resolved.page_max_side_px == 6000);
    CHECK_FALSE(resolved.detect_systems);
    CHECK(resolved.restack);
    CHECK(resolved.stitch_domain == purify::StitchDomain::kVideoRow);
    CHECK(resolved.keep_page_mask);
    // 类画像仍补齐未设置的 P 默认。
    CHECK_FALSE(resolved.enable_denoise);
    CHECK(resolved.min_deskew_deg == Catch::Approx(2.0));
}

TEST_CASE("A3 purify: config 的 stitch_domain 经 load_options 生效", "[purify][config]") {
    auto config = default_config();
    config["purify"]["stitch"]["stitch_domain"] = "scan";
    auto loaded = purify::load_options(config);
    REQUIRE(loaded.ok());
    const purify::PurifyOptions p =
        purify::resolve_for_class(loaded.take(), InputClass::kP, common::Json::object());
    CHECK(p.stitch_domain == purify::StitchDomain::kScan);

    auto loaded_v = purify::load_options(config);
    REQUIRE(loaded_v.ok());
    const purify::PurifyOptions v =
        purify::resolve_for_class(loaded_v.take(), InputClass::kV, common::Json::object());
    CHECK(v.stitch_domain == purify::StitchDomain::kScan);
    CHECK(v.system_stitch);
}
