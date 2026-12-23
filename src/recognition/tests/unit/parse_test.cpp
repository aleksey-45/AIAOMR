#include "catch_amalgamated.hpp"

#include <string>

#include "aiaomr/common/api.hpp"
#include "../../classify/parse.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::RowKind;
using aiaomr::recognition::internal::parse_response;

} // namespace

TEST_CASE("parse_response accepts Unknown and empty rows", "[recognition][parse]") {
    auto unknown = parse_response("{\"class\":\"Unknown\",\"rows\":[]}");
    REQUIRE(unknown.ok());
    REQUIRE(unknown.value().cls == InputClass::kUnknown);
    REQUIRE(unknown.value().rows.empty());
    REQUIRE(unknown.value().instrument == Instrument::kUnknown);
}

TEST_CASE("parse_response ignores coordinates, confidence and unknown fields",
          "[recognition][parse]") {
    auto parsed =
        parse_response("{\"class\":\"S\",\"instrument\":\"guitar\",\"rows\":[\"number\"],"
                       "\"coordinates\":[[1,2,3,4]],\"confidence\":0.93,\"string_count\":6}");
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value().cls == InputClass::kS);
    REQUIRE(parsed.value().instrument == Instrument::kGuitar);
    REQUIRE(parsed.value().rows.size() == 1);
    REQUIRE(parsed.value().rows[0] == RowKind::kNumber);
}

TEST_CASE("parse_response maps malformed input to E_VLM_SCHEMA", "[recognition][parse]") {
    const auto schema = aiaomr::common::ErrorCode::kVlmSchema;
    const char* bad_inputs[] = {
        "",
        "not json",
        "```json\n{\"class\":\"P\"}\n```",
        "[]",
        "{\"instrument\":\"bass\"}",
        "{\"class\":42}",
        "{\"class\":\"Q\"}",
        "{\"class\":\"P|V|S\"}",
        "{\"class\":\"P\",\"instrument\":\"drums\"}",
        "{\"class\":\"P\",\"rows\":\"staff\"}",
        "{\"class\":\"P\",\"rows\":[1]}",
        "{\"class\":\"P\",\"rows\":[\"bogus\"]}",
        "{\"class\":\"P\",\"rows\":[\"staff_tab\"]}",
        "{\"class\":\"P\",\"rows\":[\"jianpu\"]}",
        "{\"class\":\"P\",\"rows\":[\"text\"]}",
        "{\"class\":\"P\",\"rows\":[\"unknown\"]}",
        "{\"class\":\"P\",\"rows\":[\"staff\",\"tab\",\"staff\",\"tab\",\"staff\",\"tab\","
        "\"staff\",\"tab\",\"staff\"]}",
    };
    for (const char* input : bad_inputs) {
        INFO("input: " << input);
        auto parsed = parse_response(input);
        REQUIRE_FALSE(parsed.ok());
        REQUIRE(parsed.error().code == schema);
    }
}

TEST_CASE("parse_response accepts per-system rows separately from legacy flat rows",
          "[recognition][parse]") {
    auto parsed =
        parse_response("{\"class\":\"P\",\"instrument\":\"bass\","
                       "\"systems\":[[\"staff\",\"tab\"],[\"staff\",\"staff\",\"tab\"]]}");
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value().systems.size() == 2);
    REQUIRE(parsed.value().systems[0].size() == 2);
    REQUIRE(parsed.value().systems[1] ==
            std::vector<RowKind>{RowKind::kStaff, RowKind::kStaff, RowKind::kTab});
    CHECK(parsed.value().rows.empty());

    // 旧 flat rows 仍被接受；两个字段并存时由上层优先 systems。
    auto legacy = parse_response("{\"class\":\"S\",\"rows\":[\"staff\",\"tab\"]}");
    REQUIRE(legacy.ok());
    CHECK(legacy.value().rows == std::vector<RowKind>{RowKind::kStaff, RowKind::kTab});
    CHECK(legacy.value().systems.empty());
}

TEST_CASE("parse_response bounds systems to 16 rows and rejects malformed systems",
          "[recognition][parse]") {
    std::string nine = "{\"class\":\"P\",\"systems\":[[";
    for (int index = 0; index < 9; ++index) {
        if (index > 0)
            nine += ",";
        nine += "\"staff\"";
    }
    nine += "]]}";
    auto accepted = parse_response(nine);
    REQUIRE(accepted.ok());
    REQUIRE(accepted.value().systems[0].size() == 9);

    std::string seventeen = "{\"class\":\"P\",\"systems\":[[";
    for (int index = 0; index < 17; ++index) {
        if (index > 0)
            seventeen += ",";
        seventeen += "\"staff\"";
    }
    seventeen += "]]}";
    CHECK_FALSE(parse_response(seventeen).ok());

    for (const char* bad :
         {"{\"class\":\"P\",\"systems\":\"staff\"}", "{\"class\":\"P\",\"systems\":[[]]}",
          "{\"class\":\"P\",\"systems\":[[\"staff\"],\"tab\"]}",
          "{\"class\":\"P\",\"systems\":[[1]]}", "{\"class\":\"P\",\"systems\":[[\"bogus\"]]}"}) {
        INFO("input: " << bad);
        auto parsed = parse_response(bad);
        REQUIRE_FALSE(parsed.ok());
        REQUIRE(parsed.error().code == aiaomr::common::ErrorCode::kVlmSchema);
    }
}
