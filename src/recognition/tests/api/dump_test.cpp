#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::common::DumpOptions;
using aiaomr::recognition::ImageProfile;
using aiaomr::recognition::InputClass;
using aiaomr::recognition::Instrument;
using aiaomr::recognition::RowKind;

ImageProfile make_profile(InputClass cls = InputClass::kP, double confidence = 1.0) {
    ImageProfile profile;
    profile.cls = cls;
    profile.instrument = Instrument::kBass;
    profile.string_count = 4;
    profile.rows = {RowKind::kStaff, RowKind::kTab};
    profile.confidence = confidence;
    profile.provider = "stub";
    profile.model = "stub";
    profile.prompt_version = "recognition-classify-1";
    profile.schema_version = "1";
    return profile;
}

}  // namespace

TEST_CASE("dump writes profile json only", "[recognition][dump]") {
    const auto dir = aiaomr::test::temp_dir("dump_profile_only");
    const ImageProfile profile = make_profile();

    aiaomr::recognition::dump(profile, 0, DumpOptions{dir, true, true});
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
    REQUIRE(json["confidence"] == Catch::Approx(1.0));
    REQUIRE(json["provider"] == "stub");
    REQUIRE(json["prompt_version"] == "recognition-classify-1");
    REQUIRE(json["schema_version"] == "1");
}

TEST_CASE("dump is byte deterministic for the same input", "[recognition][dump]") {
    const auto first_dir = aiaomr::test::temp_dir("dump_deterministic_a");
    const auto second_dir = aiaomr::test::temp_dir("dump_deterministic_b");
    const ImageProfile profile = make_profile();

    aiaomr::recognition::dump(profile, 3, DumpOptions{first_dir, true, true});
    aiaomr::recognition::dump(profile, 3, DumpOptions{second_dir, true, true});

    REQUIRE(std::filesystem::is_regular_file(first_dir / "page_004.profile.json"));
    REQUIRE(aiaomr::test::read_text_file(first_dir / "page_004.profile.json") ==
            aiaomr::test::read_text_file(second_dir / "page_004.profile.json"));
}

TEST_CASE("dump keeps Unknown and low confidence in profile", "[recognition][dump]") {
    const auto unknown_dir = aiaomr::test::temp_dir("dump_unknown");
    aiaomr::recognition::dump(make_profile(InputClass::kUnknown, 0.0), 0,
                              DumpOptions{unknown_dir, true, true});
    auto unknown = aiaomr::common::parse_json_file(unknown_dir / "page_001.profile.json");
    REQUIRE(unknown.ok());
    REQUIRE(unknown.value()["class"] == "Unknown");
    REQUIRE(unknown.value()["confidence"] == Catch::Approx(0.0));

    const auto low_dir = aiaomr::test::temp_dir("dump_low_confidence");
    aiaomr::recognition::dump(make_profile(InputClass::kP, 0.2), 0,
                              DumpOptions{low_dir, true, true});
    auto low = aiaomr::common::parse_json_file(low_dir / "page_001.profile.json");
    REQUIRE(low.ok());
    REQUIRE(low.value()["confidence"] == Catch::Approx(0.2));
}

TEST_CASE("dump without json option writes nothing", "[recognition][dump]") {
    const ImageProfile profile = make_profile();
    aiaomr::recognition::dump(profile, 0, DumpOptions{});
    const auto dir = aiaomr::test::temp_dir("dump_disabled");
    aiaomr::recognition::dump(profile, 0, DumpOptions{dir, true, false});
    REQUIRE(std::filesystem::is_empty(dir));
}
