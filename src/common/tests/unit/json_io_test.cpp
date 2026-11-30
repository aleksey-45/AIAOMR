#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"

namespace common = aiaomr::common;

TEST_CASE("common: write_text_file/write_json_file 落盘并可读回", "[common][json][dump]") {
    const std::filesystem::path dir =
        std::filesystem::path("build") / "tmp" / "common_json_io";
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);

    REQUIRE(common::write_text_file(dir / "a.txt", "hello").ok());
    const auto parsed = common::parse_json_file(dir / "b.json");
    CHECK_FALSE(parsed.ok());   // 尚未写

    const common::Json json{{"schema_version", 1}, {"value", 7}};
    REQUIRE(common::write_json_file(dir / "b.json", json).ok());
    const auto loaded = common::parse_json_file(dir / "b.json");
    REQUIRE(loaded.ok());
    CHECK(loaded.value() == json);
}

TEST_CASE("common: 空路径落盘返回错误而不是静默成功", "[common][json][dump]") {
    const auto written = common::write_text_file({}, "x");
    REQUIRE_FALSE(written.ok());
    CHECK(written.error().code == common::ErrorCode::kToolError);
}
