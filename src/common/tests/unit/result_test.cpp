// Result 契约：失败时取 value()/take() 必须 fail-loud（抛 std::logic_error），不能把错误
// 静默读成默认值；先判 ok()/error() 的调用方与 value_or 语义不变。
#include "catch_amalgamated.hpp"

#include <stdexcept>
#include <string>

#include "aiaomr/common/api.hpp"

namespace common = aiaomr::common;

TEST_CASE("common result: 成功时 value/take/value_or 读出值", "[common][result]") {
    common::Result<int> value = 42;
    REQUIRE(value.ok());
    CHECK(static_cast<bool>(value));
    CHECK(value.value() == 42);
    CHECK(value.value_or(0) == 42);
    CHECK(value.take() == 42);

    const common::Result<std::string> text = std::string("bass");
    REQUIRE(text.ok());
    CHECK(text.value() == "bass");
    CHECK(text.value_or(std::string("none")) == "bass");
}

TEST_CASE("common result: 失败时 value/take 抛 logic_error，value_or 回退", "[common][result]") {
    common::Result<int> failed = common::make_error(common::ErrorCode::kMeasureFailed, "boom");
    REQUIRE_FALSE(failed.ok());
    CHECK_FALSE(static_cast<bool>(failed));
    CHECK(failed.error().code == common::ErrorCode::kMeasureFailed);
    CHECK(failed.error().message == "boom");
    CHECK(failed.value_or(7) == 7);
    const common::Result<int>& const_failed = failed;
    CHECK_THROWS_AS(const_failed.value(), std::logic_error);
    CHECK_THROWS_AS(failed.value(), std::logic_error);
    CHECK_THROWS_AS(failed.take(), std::logic_error);
}

TEST_CASE("common result: Result<void> 成功与错误状态", "[common][result]") {
    common::Result<void> ok;
    CHECK(ok.ok());
    CHECK(static_cast<bool>(ok));

    common::Result<void> failed =
        common::make_error(common::ErrorCode::kConfigError, "missing config");
    REQUIRE_FALSE(failed.ok());
    CHECK_FALSE(static_cast<bool>(failed));
    CHECK(failed.error().code == common::ErrorCode::kConfigError);
    CHECK(failed.error().message == "missing config");
}
