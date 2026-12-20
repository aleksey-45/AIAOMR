#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

// [measure.rests] 未知键（含已移除的类型槽位）/坏类型返回 E_CONFIG_ERROR（不静默回退）。

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;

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
}

TEST_CASE("measure.rests: 未知键/已移除 types/非 table 返回 E_CONFIG_ERROR",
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
    SECTION("已移除的 types 槽位按未知键拒绝") {
        const common::Json config = common::Json::parse(
            R"({"measure": {"rests": {"types": {"whole": {"width_min": 0.3}}}}})");
        const auto options = measure::load_rest_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("unknown config key: measure.rests.types") !=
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
