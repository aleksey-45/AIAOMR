#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;

namespace {

using aiaomr::recognition::ImageProfile;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::RowKind;
using common::DumpOptions;

ImageProfile make_profile(InputClass cls = InputClass::kP, double confidence = 1.0) {
    ImageProfile profile;
    profile.cls = cls;
    profile.instrument = Instrument::kBass;
    profile.string_count = 4;
    profile.rows = {RowKind::kStaff, RowKind::kTab};
    profile.row_plan = common::row_plan_from_kinds(profile.rows);
    profile.confidence = confidence;
    profile.provider = "stub";
    profile.model = "stub";
    profile.prompt_version = "recognition-classify-3";
    profile.schema_version = "3";
    return profile;
}

} // namespace

TEST_CASE("dump writes profile json only", "[recognition][dump]") {
    const auto dir = aiaomr::test::temp_dir("dump_profile_only");
    const ImageProfile profile = make_profile();

    const auto dumped = aiaomr::recognition::dump(profile, 0, DumpOptions{dir, true, true});
    REQUIRE(dumped.ok());
    REQUIRE(std::filesystem::is_regular_file(dir / "page_001.profile.json"));
    // recognition 不画坐标，review 不输出图片，也不写 annotations.json。
    REQUIRE_FALSE(std::filesystem::exists(dir / "page_001.png"));
    REQUIRE_FALSE(std::filesystem::exists(dir / "annotations.json"));

    auto parsed = aiaomr::common::parse_json_file(dir / "page_001.profile.json");
    REQUIRE(parsed.ok());
    const auto& json = parsed.value();
    REQUIRE(json["class"] == "P");
    REQUIRE(json["instrument"] == "bass");
    REQUIRE(json["string_count"] == 4);
    REQUIRE(json["rows"].size() == 2);
    REQUIRE(json["rows"][0] == "staff");
    REQUIRE(json["rows"][1] == "tab");
    REQUIRE(json["row_plan"]["patterns"].size() == 1);
    REQUIRE(json["row_plan"]["patterns"][0]["rows"].size() == 2);
    REQUIRE(json["row_plan"]["patterns"][0]["rows"][0]["kind"] == "staff");
    REQUIRE(json["row_plan"]["patterns"][0]["rows"][0]["disposition"] == "keep");
    REQUIRE(json["confidence"] == Catch::Approx(1.0));
    REQUIRE(json["provider"] == "stub");
    REQUIRE(json["prompt_version"] == "recognition-classify-3");
    REQUIRE(json["schema_version"] == "3");
}
