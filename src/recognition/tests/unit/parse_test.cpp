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

}  // namespace

TEST_CASE("parse_response accepts Unknown and empty rows", "[recognition][parse]") {
    auto unknown = parse_response("{\"class\":\"Unknown\",\"rows\":[]}");
    REQUIRE(unknown.ok());
    REQUIRE(unknown.value().cls == InputClass::kUnknown);
    REQUIRE(unknown.value().rows.empty());
    REQUIRE(unknown.value().instrument == Instrument::kUnknown);
}

TEST_CASE("parse_response ignores coordinates, confidence and unknown fields",
          "[recognition][parse]") {
    auto parsed = parse_response(
        "{\"class\":\"S\",\"instrument\":\"guitar\",\"rows\":[\"number\"],"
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
