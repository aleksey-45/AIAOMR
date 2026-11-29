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

TEST_CASE("parse_response accepts a full valid response", "[recognition][parse]") {
    auto parsed = parse_response(
        "{\"class\":\"P\",\"instrument\":\"bass\",\"rows\":[\"staff\",\"tab\"]}");
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value().cls == InputClass::kP);
    REQUIRE(parsed.value().instrument == Instrument::kBass);
    REQUIRE(parsed.value().rows.size() == 2);
    REQUIRE(parsed.value().rows[0] == RowKind::kStaff);
    REQUIRE(parsed.value().rows[1] == RowKind::kTab);
    REQUIRE(parsed.value().warnings.empty());
}

TEST_CASE("parse_response defaults missing instrument/rows", "[recognition][parse]") {
    auto parsed = parse_response("{\"class\":\"V\"}");
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value().cls == InputClass::kV);
    REQUIRE(parsed.value().instrument == Instrument::kUnknown);
    REQUIRE(parsed.value().rows.empty());
}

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

TEST_CASE("parse_response accepts eight rows and warns on adjacent duplicates",
          "[recognition][parse]") {
    auto eight = parse_response(
        "{\"class\":\"P\",\"rows\":[\"staff\",\"tab\",\"staff\",\"tab\",\"number\","
        "\"staff\",\"tab\",\"number\"]}");
    REQUIRE(eight.ok());
    REQUIRE(eight.value().rows.size() == 8);
    REQUIRE(eight.value().rows[4] == RowKind::kNumber);

    auto duplicate = parse_response("{\"class\":\"P\",\"rows\":[\"staff\",\"staff\",\"tab\"]}");
    REQUIRE(duplicate.ok());
    REQUIRE(duplicate.value().rows.size() == 3);
    REQUIRE(duplicate.value().warnings.size() == 1);
    REQUIRE(duplicate.value().warnings[0].find("adjacent duplicate") != std::string::npos);
    REQUIRE(duplicate.value().warnings[0].find("staff") != std::string::npos);

    auto non_adjacent =
        parse_response("{\"class\":\"P\",\"rows\":[\"staff\",\"tab\",\"staff\"]}");
    REQUIRE(non_adjacent.ok());
    REQUIRE(non_adjacent.value().warnings.empty());
}
