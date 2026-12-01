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
