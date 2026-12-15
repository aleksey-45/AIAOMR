#include "catch_amalgamated.hpp"

#include "aiaomr/purify/api.hpp"

using aiaomr::common::Json;

TEST_CASE("load_options reads nested purify sections", "[purify][config]") {
    const Json config = Json::parse(R"({
        "purify": {
            "deskew": {"enable_deskew": false, "min_deskew_deg": 0.7, "max_deskew_deg": 4.0},
            "clean": {"enable_denoise": false, "min_overlap": 0.08,
                      "max_ui_cover": 0.5, "content_margin": 0.02},
            "scale": {"min_staff_spacing_px": 18.0, "max_staff_spacing_px": 32.0},
            "stitch": {"stitch_domain": "scan", "system_margin_deg": 1.0,
                       "mark_margin_deg": 2.0, "restack_gap_deg": 1.5}
        }
    })");
    auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    REQUIRE_FALSE(options.value().enable_deskew);
    REQUIRE_FALSE(options.value().enable_denoise);
    REQUIRE(options.value().min_deskew_deg == Catch::Approx(0.7));
    REQUIRE(options.value().max_deskew_deg == Catch::Approx(4.0));
    REQUIRE(options.value().min_overlap == Catch::Approx(0.08));
    REQUIRE(options.value().max_ui_cover == Catch::Approx(0.5));
    REQUIRE(options.value().content_margin == Catch::Approx(0.02));
    REQUIRE(options.value().min_staff_spacing_px == Catch::Approx(18.0));
    REQUIRE(options.value().max_staff_spacing_px == Catch::Approx(32.0));
    REQUIRE(options.value().stitch_domain == aiaomr::purify::StitchDomain::kScan);
    REQUIRE(options.value().system_margin_deg == Catch::Approx(1.0));
    REQUIRE(options.value().mark_margin_deg == Catch::Approx(2.0));
    REQUIRE(options.value().restack_gap_deg == Catch::Approx(1.5));
    // 检测默认开启，且不是 TOML 键（配置里没有也保持默认 true）。
    REQUIRE(options.value().detect_systems);
    REQUIRE_FALSE(options.value().restack);
}

TEST_CASE("load_options purify falls back to defaults", "[purify][config]") {
    const Json config = Json::object();
    auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    REQUIRE(options.value().enable_deskew);
    REQUIRE(options.value().enable_denoise);
    REQUIRE(options.value().input_max_side_px == 0);
    REQUIRE(options.value().page_max_side_px == 0);
    REQUIRE(aiaomr::purify::effective_input_max_side(options.value()) == 4096);
    REQUIRE(aiaomr::purify::effective_page_max_side(options.value()) == 4096);
    REQUIRE(options.value().max_pages == 64);
    // D1：detect_systems 默认 true；restack 仍默认 false（仅显式开启）。
    REQUIRE(aiaomr::purify::PurifyOptions{}.detect_systems);
    REQUIRE(options.value().detect_systems);
    REQUIRE_FALSE(options.value().restack);
}

TEST_CASE("load_options purify accepts legacy flat keys", "[purify][config]") {
    const Json config = Json::parse(R"({"purify": {"min_deskew_deg": 0.8}})");
    auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    REQUIRE(options.value().min_deskew_deg == Catch::Approx(0.8));
}

TEST_CASE("load_options purify ignores wrong types", "[purify][config]") {
    const Json config =
        Json::parse(R"({"purify": {"clean": {"content_margin": "wide"}}})");
    auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    REQUIRE(options.value().content_margin == Catch::Approx(0.01));
}
