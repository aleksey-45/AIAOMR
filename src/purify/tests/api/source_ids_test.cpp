#include "catch_amalgamated.hpp"

#include <string>
#include <vector>

#include "../synthetic.hpp"

using namespace aiaomr::purify::test;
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

TEST_CASE("P 多页使用传入的 source_ids", "[purify][source_ids]") {
    std::vector<aiaomr::common::Image> frames{make_music_page(320, 240),
                                              make_music_page(320, 240)};
    purify::PurifyOptions options;
    options.source_ids = {"page_a.png", "page_b.png"};
    auto result = purify::purify(
        std::span<const aiaomr::common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kP), options);
    REQUIRE(result.ok());
    REQUIRE(result.value().pages.size() == 2);
    REQUIRE(result.value().pages[0].source_id == "page_a.png");
    REQUIRE(result.value().pages[1].source_id == "page_b.png");
    REQUIRE(result.value().pages[0].index == 0);
    REQUIRE(result.value().pages[1].index == 1);
}

TEST_CASE("P 多页 source_ids 不足时回退自动名", "[purify][source_ids]") {
    std::vector<aiaomr::common::Image> frames{make_music_page(320, 240),
                                              make_music_page(320, 240)};
    purify::PurifyOptions options;
    options.source_ids = {"only_first.png"};
    auto result = purify::purify(
        std::span<const aiaomr::common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kP), options);
    REQUIRE(result.ok());
    REQUIRE(result.value().pages.size() == 2);
    REQUIRE(result.value().pages[0].source_id == "only_first.png");
    REQUIRE(result.value().pages[1].source_id == "frame_001");
}
