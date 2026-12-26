// A6 配置单源：层 loader 是唯一键清单/校验器；CLI validate_config 对 recognition/measure 与之一致。
// （--help / cwd 等 CLI 入口测试见 config_cli_test.cpp。）
#include "catch_amalgamated.hpp"

#include <string>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "core/config.hpp"

namespace {

namespace common = aiaomr::common;
namespace cli = aiaomr::cli;

} // namespace

TEST_CASE("A6 config: CLI validate_config 与 recognition/measure loader 错误语义一致") {
    const common::Json bad_recognition =
        common::Json::parse(R"({"recognition": {"max_side_px": "wide"}})");
    const auto cli_recognition = cli::validate_config(bad_recognition);
    const auto layer_recognition = aiaomr::recognition::load_options(bad_recognition);
    REQUIRE_FALSE(cli_recognition.ok());
    REQUIRE_FALSE(layer_recognition.ok());
    CHECK(cli_recognition.error().message == layer_recognition.error().message);

    const common::Json bad_rests =
        common::Json::parse(R"({"measure": {"rests": {"band_pad_deg": "bad"}}})");
    const auto cli_rests = cli::validate_config(bad_rests);
    const auto layer_rests = aiaomr::measure::load_rest_options(bad_rests);
    REQUIRE_FALSE(cli_rests.ok());
    REQUIRE_FALSE(layer_rests.ok());
    CHECK(cli_rests.error().message == layer_rests.error().message);

    const common::Json bad_measure = common::Json::parse(R"({"measure": {"top_pad_deg": 0.5}})");
    const auto cli_measure = cli::validate_config(bad_measure);
    const auto layer_measure = aiaomr::measure::load_options(bad_measure);
    REQUIRE_FALSE(cli_measure.ok());
    REQUIRE_FALSE(layer_measure.ok());
    CHECK(cli_measure.error().message == layer_measure.error().message);
}

TEST_CASE("A6 config: recognition.string_count 越界在配置期报错（不拖到 recognize）") {
    const common::Json too_many = common::Json::parse(R"({"recognition": {"string_count": 13}})");
    const auto loaded = aiaomr::recognition::load_options(too_many);
    REQUIRE_FALSE(loaded.ok());
    CHECK(loaded.error().code == common::ErrorCode::kConfigError);
    REQUIRE_FALSE(cli::validate_config(too_many).ok());

    const auto in_range = aiaomr::recognition::load_options(
        common::Json::parse(R"({"recognition": {"string_count": 6}})"));
    REQUIRE(in_range.ok());
    REQUIRE(in_range.value().string_count_hint.has_value());
    CHECK(*in_range.value().string_count_hint == 6);

    // 1..3 按 spec 忽略（不写 hint）。
    const auto ignored = aiaomr::recognition::load_options(
        common::Json::parse(R"({"recognition": {"string_count": 2}})"));
    REQUIRE(ignored.ok());
    CHECK_FALSE(ignored.value().string_count_hint.has_value());
}
