#include "catch_amalgamated.hpp"

#include "../synthetic.hpp"

using namespace aiaomr::purify::test;
namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;

namespace {

recognition::ImageProfile profile_of(recognition::InputClass cls) {
    recognition::ImageProfile profile;
    profile.cls = cls;
    profile.provider = "test";
    return profile;
}

}  // namespace

TEST_CASE("to_json keeps purify report contract", "[purify][serialize]") {
    const auto image = make_music_page(320, 240);
    auto set_result = purify::purify(image, profile_of(recognition::InputClass::kP),
                                     purify::PurifyOptions{});
    REQUIRE(set_result.ok());
    set_result.value().report.duration_ms = 12.5;

    const common::Json json = purify::to_json(set_result.value());
    REQUIRE(json["schema_version"] == 1);
    REQUIRE(json["layer"] == "purify");
    REQUIRE(json["class"] == "P");
    REQUIRE(json["input_frames"] == 1);
    REQUIRE(json["output_pages"] == 1);
    REQUIRE(json["duration_ms"] == Catch::Approx(12.5));
    REQUIRE(json["pages"].size() == 1);
    REQUIRE(json["pages"][0]["width"].get<int>() > 0);
    REQUIRE(json["pages"][0]["height"].get<int>() > 0);
    REQUIRE(json["pages"][0]["content"].size() == 4);
    REQUIRE(json["pages"][0]["mask"]["width"] == json["pages"][0]["width"]);
    REQUIRE(json["pages"][0]["mask"]["height"] == json["pages"][0]["height"]);
    REQUIRE(json["pages"][0]["mask"]["coverage"].get<double>() >= 0.0);
    REQUIRE(json["pages"][0]["seams"].is_array());
    REQUIRE(json["warnings"].is_array());
}

TEST_CASE("to_json serializes warnings", "[purify][serialize]") {
    purify::PurifiedSet set;
    set.report.cls = purify::PurifyClass::kV;
    set.report.input_frames = 2;
    set.report.dropped_frames = 1;
    set.report.output_pages = 1;
    purify::PurifyWarning warning;
    warning.code = "low_overlap";
    warning.message = "kept separate pages";
    warning.where = common::Rect{1, 2, 3, 4};
    set.report.warnings.push_back(warning);

    const common::Json json = purify::to_json(set);
    REQUIRE(json["class"] == "V");
    REQUIRE(json["dropped_frames"] == 1);
    REQUIRE(json["warnings"].size() == 1);
    REQUIRE(json["warnings"][0]["code"] == "low_overlap");
    REQUIRE(json["warnings"][0]["where"].size() == 4);
}
