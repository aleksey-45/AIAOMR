// A6 配置单源：层 loader 是唯一键清单/校验器；CLI validate_config 与之一致。
// （--help / cwd 等 CLI 入口测试见 config_cli_test.cpp。）
#include "catch_amalgamated.hpp"

#include <string>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "core/config.hpp"

namespace {

namespace common = aiaomr::common;
namespace cli = aiaomr::cli;

} // namespace

TEST_CASE("A6 config: CLI validate_config 与各层 loader 错误语义一致") {
    const common::Json bad_purify =
        common::Json::parse(R"({"purify": {"clean": {"content_margin": "wide"}}})");
    const auto cli_purify = cli::validate_config(bad_purify);
    const auto layer_purify = aiaomr::purify::load_options(bad_purify);
    REQUIRE_FALSE(cli_purify.ok());
    REQUIRE_FALSE(layer_purify.ok());
    CHECK(cli_purify.error().code == common::ErrorCode::kConfigError);
    CHECK(cli_purify.error().message == layer_purify.error().message);

    const common::Json bad_skeleton = common::Json::parse(R"({"skeleton": {"max_pages": "many"}})");
    const auto cli_skeleton = cli::validate_config(bad_skeleton);
    const auto layer_skeleton = aiaomr::skeleton::load_options(bad_skeleton);
    REQUIRE_FALSE(cli_skeleton.ok());
    REQUIRE_FALSE(layer_skeleton.ok());
    CHECK(cli_skeleton.error().message == layer_skeleton.error().message);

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
