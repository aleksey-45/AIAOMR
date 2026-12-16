#include "catch_amalgamated.hpp"

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

TEST_CASE("staff timing: 空裁片返回错误，不产生计时") {
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = 20.0f;
    const auto result = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    CHECK_FALSE(result.ok());
}
