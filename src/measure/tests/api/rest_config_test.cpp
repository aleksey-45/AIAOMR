#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

// [measure.rests] 参数映射：缺键回退默认、每类 types.<kind> 可覆盖；未知键/坏类型/未知
// 休止类型返回 E_CONFIG_ERROR（不静默回退）。

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;

TEST_CASE("measure.rests: 缺段返回默认值", "[measure][rests][config]") {
    const common::Json config = common::Json::object();
    const auto options = measure::load_rest_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.global.band_pad_deg == 0.5);
    CHECK(options.value().thresholds.types[0].area_max_deg2 == 0.95);
}

TEST_CASE("measure.rests: 全局与每类参数可覆盖", "[measure][rests][config]") {
    const common::Json config = common::Json::parse(R"({
        "measure": {"rests": {
            "band_pad_deg": 0.7,
            "types": {"whole": {"width_max_deg": 1.2, "area_max_deg2": 0.5}}
        }}
    })");
    const auto options = measure::load_rest_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.global.band_pad_deg == 0.7);
    CHECK(options.value().thresholds.types[0].width_max_deg == 1.2);
    CHECK(options.value().thresholds.types[0].area_max_deg2 == 0.5);
}

TEST_CASE("measure.rests: 坏类型返回 E_CONFIG_ERROR 并点名完整路径", "[measure][rests][config]") {
    SECTION("全局键") {
        const common::Json config =
            common::Json::parse(R"({"measure": {"rests": {"band_pad_deg": "bad"}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("measure.rests.band_pad_deg") != std::string::npos);
        CHECK(options.error().message.find("expected number") != std::string::npos);
    }
    SECTION("types 整型键") {
        const common::Json config = common::Json::parse(
            R"({"measure": {"rests": {"types": {"whole": {"hooks_min": 1.5}}}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("measure.rests.types.whole.hooks_min") !=
              std::string::npos);
        CHECK(options.error().message.find("expected integer") != std::string::npos);
    }
    SECTION("types 浮点键") {
        const common::Json config = common::Json::parse(
            R"({"measure": {"rests": {"types": {"half": {"fill_min": "solid"}}}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("measure.rests.types.half.fill_min") !=
              std::string::npos);
    }
}

TEST_CASE("measure.rests: 未知键/未知休止类型/非 table 返回 E_CONFIG_ERROR",
          "[measure][rests][config]") {
    SECTION("未知 rests 键") {
        const common::Json config =
            common::Json::parse(R"({"measure": {"rests": {"band_pad": 0.5}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("unknown config key: measure.rests.band_pad") !=
              std::string::npos);
    }
    SECTION("未知 types 键") {
        const common::Json config = common::Json::parse(
            R"({"measure": {"rests": {"types": {"whole": {"width_min": 0.3}}}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("measure.rests.types.whole.width_min") !=
              std::string::npos);
    }
    SECTION("未知休止类型") {
        const common::Json config = common::Json::parse(
            R"({"measure": {"rests": {"types": {"128th": {"fill_min": 0.1}}}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("measure.rests.types.128th") != std::string::npos);
    }
    SECTION("types 写成标量") {
        const common::Json config = common::Json::parse(R"({"measure": {"rests": {"types": 3}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("config measure.rests.types") != std::string::npos);
    }
    SECTION("types.<kind> 写成标量") {
        const common::Json config =
            common::Json::parse(R"({"measure": {"rests": {"types": {"whole": 3}}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("config measure.rests.types.whole") !=
              std::string::npos);
    }
    SECTION("未知 [measure] 顶层键") {
        const common::Json config = common::Json::parse(R"({"measure": {"top_pad_deg": 0.5}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("unknown config key: measure.top_pad_deg") !=
              std::string::npos);
    }
}
