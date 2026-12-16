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

TEST_CASE("measure.rests: 9 个全局键逐键覆盖到对应字段", "[measure][rests][config]") {
    // spec 默认值表逐键三方校验只证明“键被读取/默认一致”；这里锁每个键覆盖的是目标字段。
    const common::Json config = common::Json::parse(R"({
        "measure": {"rests": {
            "band_pad_deg": 0.7,
            "merge_overlap": 0.42,
            "merge_gap_deg": 0.8,
            "min_area_deg2": 0.03,
            "min_width_deg": 0.4,
            "max_width_deg": 1.9,
            "min_height_deg": 0.2,
            "max_height_deg": 3.8,
            "tab_pad_deg": 0.75
        }}
    })");
    const auto options = measure::load_rest_options(config);
    REQUIRE(options.ok());
    measure::RestThresholds::Global expected;
    expected.band_pad_deg = 0.7;
    expected.merge_overlap = 0.42;
    expected.merge_gap_deg = 0.8;
    expected.min_area_deg2 = 0.03;
    expected.min_width_deg = 0.4;
    expected.max_width_deg = 1.9;
    expected.min_height_deg = 0.2;
    expected.max_height_deg = 3.8;
    expected.tab_pad_deg = 0.75;
    CHECK(options.value().thresholds.global == expected);
}

TEST_CASE("measure.rests: types.<kind> 的 12 个字段逐键覆盖", "[measure][rests][config]") {
    const common::Json config = common::Json::parse(R"({
        "measure": {"rests": {"types": {"16th": {
            "width_min_deg": 0.52,
            "width_max_deg": 1.45,
            "height_min_deg": 1.62,
            "height_max_deg": 2.82,
            "fill_min": 0.21,
            "fill_max": 0.64,
            "aspect_min": 1.05,
            "aspect_max": 4.05,
            "area_min_deg2": 0.11,
            "area_max_deg2": 2.36,
            "hooks_min": 1,
            "hooks_max": 3
        }}}}
    })");
    const auto options = measure::load_rest_options(config);
    REQUIRE(options.ok());
    measure::RestTypeSpec expected;
    expected.width_min_deg = 0.52;
    expected.width_max_deg = 1.45;
    expected.height_min_deg = 1.62;
    expected.height_max_deg = 2.82;
    expected.fill_min = 0.21;
    expected.fill_max = 0.64;
    expected.aspect_min = 1.05;
    expected.aspect_max = 4.05;
    expected.area_min_deg2 = 0.11;
    expected.area_max_deg2 = 2.36;
    expected.hooks_min = 1;
    expected.hooks_max = 3;
    // kKindKeys 顺序：whole/half/quarter/8th/16th/...，16th 下标 4。
    CHECK(options.value().thresholds.types[4] == expected);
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
