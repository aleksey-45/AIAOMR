// M7/P0-1：input_max_side_px / page_max_side_px 两个显式口径的契约测试。
#include "catch_amalgamated.hpp"

#include "aiaomr/purify/api.hpp"

using aiaomr::common::Json;
using aiaomr::purify::effective_input_max_side;
using aiaomr::purify::effective_page_max_side;

TEST_CASE("purify side split: effective 值优先显式键、0 回退 4096 默认",
          "[purify][config][split]") {
    aiaomr::purify::PurifyOptions options;
    CHECK(effective_input_max_side(options) == 4096);
    CHECK(effective_page_max_side(options) == 4096);
    options.input_max_side_px = 8192;
    CHECK(effective_input_max_side(options) == 8192);
    CHECK(effective_page_max_side(options) == 4096);
    options.page_max_side_px = 2048;
    CHECK(effective_page_max_side(options) == 2048);
    options.input_max_side_px = 0;
    CHECK(effective_input_max_side(options) == 4096);
}

TEST_CASE("purify side split: 侧边上限是运行期/CLI，不从 TOML 读取",
          "[purify][config][split]") {
    const Json config = Json::parse(R"({
        "purify": {
            "input_max_side_px": 8192,
            "page_max_side_px": 2048
        }
    })");
    const auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().input_max_side_px == 0);
    CHECK(options.value().page_max_side_px == 0);
    CHECK(effective_input_max_side(options.value()) == 4096);
    CHECK(effective_page_max_side(options.value()) == 4096);
}

TEST_CASE("purify side split: 旧 max_side 键被忽略", "[purify][config][split]") {
    const Json config = Json::parse(R"({ "purify": { "max_side_px": 2048 } })");
    const auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().input_max_side_px == 0);
    CHECK(options.value().page_max_side_px == 0);
    CHECK(effective_input_max_side(options.value()) == 4096);
    CHECK(effective_page_max_side(options.value()) == 4096);
}
