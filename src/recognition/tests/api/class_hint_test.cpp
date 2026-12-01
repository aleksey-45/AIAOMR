#include "catch_amalgamated.hpp"

#include <optional>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"

namespace common = aiaomr::common;
namespace recognition = aiaomr::recognition;

namespace {

common::Image make_image() {
    common::Image image;
    image.width = 64;
    image.height = 64;
    image.channels = 3;
    image.pixels.assign(64 * 64 * 3, 255);
    return image;
}

} // namespace

TEST_CASE("recognition --class Unknown 的 confidence 按契约归零") {
    recognition::RecognizeOptions options;
    options.class_hint = recognition::InputClass::kUnknown;
    const auto profile = recognition::recognize(make_image(), options);
    REQUIRE(profile.ok());
    CHECK(profile.value().cls == recognition::InputClass::kUnknown);
    CHECK(profile.value().confidence == 0.0);
}

TEST_CASE("recognition --class 路径拒绝越界弦数") {
    recognition::RecognizeOptions options;
    options.class_hint = recognition::InputClass::kP;
    options.string_count_hint = 13;
    const auto profile = recognition::recognize(make_image(), options);
    CHECK_FALSE(profile.ok());
}