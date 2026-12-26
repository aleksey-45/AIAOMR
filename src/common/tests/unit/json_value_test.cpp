// json_value 对越界整数必须回退 fallback：nlohmann 的 get<T>() 会直接 static_cast
// （4294967296 → 0），配置里的越界值不能静默变成另一个合法值。
#include "catch_amalgamated.hpp"

#include <cstdint>

#include "aiaomr/common/api.hpp"

namespace common = aiaomr::common;

TEST_CASE("common json_value: 越界整数回退 fallback，不静默截断", "[common][json]") {
    const common::Json table = common::Json::parse(
        R"({"ok": 42, "over": 2147483648, "under": -2147483649, "huge": 18446744073709551615})");
    CHECK(common::json_value<int>(table, "ok", 7) == 42);
    CHECK(common::json_value<int>(table, "over", 7) == 7);
    CHECK(common::json_value<int>(table, "under", 7) == 7);
    CHECK(common::json_value<int>(table, "huge", 7) == 7);
    CHECK(common::json_value<int>(table, "missing", 7) == 7);
    // 边界内仍读出原值。
    CHECK(common::json_value<int>(common::Json::parse(R"({"x": 2147483647})"), "x", 0) ==
          2147483647);
    CHECK(common::json_value<int>(common::Json::parse(R"({"x": -2147483648})"), "x", 0) ==
          -2147483648);
    // 无符号目标：负数越界，uint64 上界内仍读出。
    CHECK(common::json_value<std::uint32_t>(table, "under", 7u) == 7u);
    CHECK(common::json_value<std::uint64_t>(table, "huge", 0) == 18446744073709551615ull);
}
