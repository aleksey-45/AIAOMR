#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

// [measure.rests] 参数映射：缺键回退默认、坏类型回退默认、每类 types.<kind> 可覆盖。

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
    const common::Json config = {
        {"measure",
         {{"rests",
           {{"band_pad_deg", 0.7},
            {"types", {{"whole", {{"width_max_deg", 1.2}, {"area_max_deg2", 0.5}}}}}}}}}};
    const auto options = measure::load_rest_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.global.band_pad_deg == 0.7);
    CHECK(options.value().thresholds.types[0].width_max_deg == 1.2);
    CHECK(options.value().thresholds.types[0].area_max_deg2 == 0.5);
}

TEST_CASE("measure.rests: 坏类型回退默认", "[measure][rests][config]") {
    const common::Json config = {
        {"measure", {{"rests", {{"band_pad_deg", "bad"}, {"hook_row_gap_px", 2.5}}}}}};
    const auto options = measure::load_rest_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.global.band_pad_deg == 0.5);
    CHECK(options.value().thresholds.global.hook_row_gap_px == 2);
}
