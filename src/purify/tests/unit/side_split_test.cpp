// M7/P0-1：max_side_px 拆成 input_max_side_px / page_max_side_px 的契约测试。
#include "catch_amalgamated.hpp"

#include "aiaomr/purify/api.hpp"

using aiaomr::common::Json;
using aiaomr::purify::effective_input_max_side;
using aiaomr::purify::effective_page_max_side;

TEST_CASE("purify side split: effective 值优先显式键、回退 deprecated max_side",
          "[purify][config][split]") {
    aiaomr::purify::PurifyOptions options;
    CHECK(effective_input_max_side(options) == 4096);
    CHECK(effective_page_max_side(options) == 4096);
    options.input_max_side_px = 8192;
    CHECK(effective_input_max_side(options) == 8192);
    CHECK(effective_page_max_side(options) == 4096);
    options.page_max_side_px = 2048;
    CHECK(effective_page_max_side(options) == 2048);
    options.max_side_px = 1000;
    CHECK(effective_input_max_side(options) == 8192);
    CHECK(effective_page_max_side(options) == 2048);
}

TEST_CASE("purify side split: config 解析新键；page 设置时 deprecated max_side 镜像",
          "[purify][config][split]") {
    const Json config = Json::parse(R"({
        "purify": {
            "max_side_px": 4096,
            "input_max_side_px": 8192,
            "page_max_side_px": 2048
        }
    })");
    const auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().input_max_side_px == 8192);
    CHECK(options.value().page_max_side_px == 2048);
    CHECK(options.value().max_side_px == 2048);  // deprecated 别名 = page，兼容未迁移输出侧
    CHECK(effective_input_max_side(options.value()) == 8192);
    CHECK(effective_page_max_side(options.value()) == 2048);
}

TEST_CASE("purify side split: 只给旧 max_side 时两路都回退旧值", "[purify][config][split]") {
    const Json config = Json::parse(R"({ "purify": { "max_side_px": 2048 } })");
    const auto options = aiaomr::purify::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().input_max_side_px == 0);
    CHECK(options.value().page_max_side_px == 0);
    CHECK(effective_input_max_side(options.value()) == 2048);
    CHECK(effective_page_max_side(options.value()) == 2048);
}
