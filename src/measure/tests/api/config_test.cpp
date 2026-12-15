// measure：top-level 阈值已内聚为算法常量；[measure] 段只剩 rests 子段。
#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;

TEST_CASE("measure config: 无 top-level 覆盖，返回默认阈值", "[measure][config]") {
    const auto options = measure::load_options(common::Json::object());
    REQUIRE(options.ok());
    CHECK(options.value().thresholds == measure::MeasureThresholds{});
}

TEST_CASE("measure config: 仅允许 rests 子段", "[measure][config]") {
    SECTION("空 [measure] 与合法 rests 都通过") {
        REQUIRE(measure::load_options(common::Json::parse(R"({"measure": {}})")).ok());
        REQUIRE(measure::load_options(
                    common::Json::parse(R"({"measure": {"rests": {"band_pad_deg": 0.5}}})"))
                    .ok());
    }
    SECTION("未知顶层键") {
        const auto options =
            measure::load_options(common::Json::parse(R"({"measure": {"top_pad_deg": 0.5}})"));
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("unknown config key: measure.top_pad_deg") !=
              std::string::npos);
    }
    SECTION("[measure] 写成标量") {
        const auto options = measure::load_options(common::Json::parse(R"({"measure": 3})"));
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("config measure") != std::string::npos);
    }
    SECTION("[measure.rests] 写成标量") {
        const auto options =
            measure::load_options(common::Json::parse(R"({"measure": {"rests": 3}})"));
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("config measure.rests") != std::string::npos);
    }
}
