#include "catch_amalgamated.hpp"

#include "aiaomr/purify/api.hpp"

using aiaomr::common::Json;

TEST_CASE("load_options reads purify section", "[purify][config]") {
    const Json config = Json::parse(R"({
        "purify": {
            "enable_deskew": false,
            "enable_denoise": false,
            "min_deskew_deg": 0.7,
            "max_deskew_deg": 4.0,
            "min_overlap": 0.08,
            "max_ui_cover": 0.5,
            "content_margin": 0.02,
            "input_max_side_px": 1024,
            "page_max_side_px": 2048,
            "max_pages": 8,
            "system_stitch": true,
            "row_mode": false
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
    REQUIRE(options.value().input_max_side_px == 1024);
    REQUIRE(options.value().page_max_side_px == 2048);
    REQUIRE(options.value().max_pages == 8);
    REQUIRE(options.value().system_stitch);
    REQUIRE_FALSE(options.value().row_mode);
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
    // 行模式默认开：乱序 V 截图不传任何开关也要走行模式（有序输入由运行时检测回旧路径）。
    REQUIRE(options.value().row_mode);
}

TEST_CASE("load_options purify ignores wrong types", "[purify][config]") {
    const Json config = Json::parse(R"({"purify": {"page_max_side_px": "big"}})");
    auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    REQUIRE(options.value().page_max_side_px == 0);
    REQUIRE(aiaomr::purify::effective_page_max_side(options.value()) == 4096);
}
