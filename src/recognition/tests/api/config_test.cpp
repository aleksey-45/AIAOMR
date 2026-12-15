#include "catch_amalgamated.hpp"

#include <filesystem>

#include "aiaomr/recognition/api.hpp"

using aiaomr::common::Json;

TEST_CASE("load_options reads recognition section", "[recognition][config]") {
    const Json config = Json::parse(R"({
        "recognition": {
            "max_side_px": 800,
            "max_pixels": 500000,
            "min_side_px": 600,
            "jpeg_quality": 70,
            "timeout_ms": 45000,
            "max_retries": 2,
            "string_count": 5
        }
    })");
    auto options = aiaomr::recognition::load_options(config);
    REQUIRE(options.ok());
    REQUIRE(options.value().max_side_px == 800);
    REQUIRE(options.value().max_pixels == 500000);
    REQUIRE(options.value().min_side_px == 600);
    REQUIRE(options.value().jpeg_quality == 70);
    REQUIRE(options.value().timeout_ms == 45000);
    REQUIRE(options.value().max_retries == 2);
    REQUIRE(options.value().string_count_hint.has_value());
    REQUIRE(*options.value().string_count_hint == 5);
}

TEST_CASE("load_options falls back to defaults", "[recognition][config]") {
    const Json config = Json::object();
    auto options = aiaomr::recognition::load_options(config);
    REQUIRE(options.ok());
    REQUIRE(options.value().max_side_px == 1600);
    REQUIRE(options.value().max_pixels == 1200000);
    REQUIRE_FALSE(options.value().string_count_hint.has_value());
}

TEST_CASE("load_options rejects wrong types", "[recognition][config]") {
    const Json config = Json::parse(R"({"recognition": {"max_side_px": "wide"}})");
    auto options = aiaomr::recognition::load_options(config);
    REQUIRE_FALSE(options.ok());
    CHECK(options.error().code == aiaomr::common::ErrorCode::kConfigError);
    CHECK(options.error().message.find("recognition.max_side_px") != std::string::npos);
    CHECK(options.error().message.find("expected integer") != std::string::npos);
}

TEST_CASE("load_options rejects unknown keys and non-table section", "[recognition][config]") {
    SECTION("unknown key") {
        const Json config = Json::parse(R"({"recognition": {"max_side": 800}})");
        auto options = aiaomr::recognition::load_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == aiaomr::common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("recognition.max_side") != std::string::npos);
    }
    SECTION("section written as scalar") {
        const Json config = Json::parse(R"({"recognition": 3})");
        auto options = aiaomr::recognition::load_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == aiaomr::common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("recognition") != std::string::npos);
    }
}

TEST_CASE("load_options does not accept string_count below 4", "[recognition][config]") {
    const Json config = Json::parse(R"({"recognition": {"string_count": 3}})");
    auto options = aiaomr::recognition::load_options(config);
    REQUIRE(options.ok());
    REQUIRE_FALSE(options.value().string_count_hint.has_value());
}

TEST_CASE("load_options reads recognition.stub_path (P0-12)", "[recognition][config]") {
    const Json config = Json::parse(R"({"recognition": {"stub_path": "fixtures/stub_dir"}})");
    auto options = aiaomr::recognition::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().stub_path == std::filesystem::path("fixtures/stub_dir"));
}

TEST_CASE("load_options leaves stub_path empty when missing and rejects wrong type (P0-12)",
          "[recognition][config]") {
    auto missing = aiaomr::recognition::load_options(Json::object());
    REQUIRE(missing.ok());
    CHECK(missing.value().stub_path.empty());
    auto wrong_type =
        aiaomr::recognition::load_options(Json::parse(R"({"recognition": {"stub_path": 3}})"));
    REQUIRE_FALSE(wrong_type.ok());
    CHECK(wrong_type.error().code == aiaomr::common::ErrorCode::kConfigError);
    CHECK(wrong_type.error().message.find("recognition.stub_path") != std::string::npos);
}
