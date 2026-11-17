#include "catch_amalgamated.hpp"

#include "aiaomr/recognition/api.hpp"
#include "../test_helpers.hpp"

using aiaomr::recognition::ImageProfile;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::RowKind;

TEST_CASE("to_json keeps profile contract fields", "[recognition][serialize]") {
    ImageProfile profile;
    profile.cls = InputClass::kV;
    profile.instrument = Instrument::kBass;
    profile.string_count = 5;
    profile.rows = {RowKind::kStaff, RowKind::kTab};
    profile.confidence = 1.0;
    profile.provider = "stub";
    profile.model = "model-x";
    profile.prompt_version = "recognition-classify-1";
    profile.schema_version = "1";

    const aiaomr::common::Json json = aiaomr::recognition::to_json(profile);
    REQUIRE(json["class"] == "V");
    REQUIRE(json["instrument"] == "bass");
    REQUIRE(json["string_count"] == 5);
    REQUIRE(json["rows"].size() == 2);
    REQUIRE(json["rows"][0] == "staff");
    REQUIRE(json["rows"][1] == "tab");
    REQUIRE(json["confidence"] == Catch::Approx(1.0));
    REQUIRE(json["provider"] == "stub");
    REQUIRE(json["model"] == "model-x");
    REQUIRE(json["prompt_version"] == "recognition-classify-1");
    REQUIRE(json["schema_version"] == "1");
}

TEST_CASE("to_json maps unknown enum values", "[recognition][serialize]") {
    ImageProfile profile;
    const aiaomr::common::Json json = aiaomr::recognition::to_json(profile);
    REQUIRE(json["class"] == "Unknown");
    REQUIRE(json["instrument"] == "unknown");
    REQUIRE(json["rows"].empty());
    REQUIRE(json["string_count"] == 0);
}
