#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>
#include <vector>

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

purify::PurifyOptions default_options() {
    purify::PurifyOptions options;
    options.max_side_px = 4096;
    return options;
}

bool exists(const std::filesystem::path& dir, const std::string& name) {
    return std::filesystem::is_regular_file(dir / name);
}

}  // namespace

TEST_CASE("dump: P 页只写 purified.png + annotations，不写 before/after/mask/stitch",
          "[purify][dump]") {
    const auto image = make_music_page(400, 300);
    const auto set_result =
        purify::purify(image, profile_of(recognition::InputClass::kP), default_options());
    REQUIRE(set_result.ok());
    const auto dir = make_temp_dir("dump_p");
    purify::dump(set_result.value(), common::DumpOptions{dir, true, true});
    CHECK(exists(dir, "page_001.purified.png"));
    CHECK_FALSE(exists(dir, "page_001.before.png"));
    CHECK_FALSE(exists(dir, "page_001.after.png"));
    CHECK_FALSE(exists(dir, "page_001.mask.png"));
    CHECK_FALSE(exists(dir, "page_001.stitch.png"));
    CHECK(exists(dir, "annotations.json"));

    const auto annotations = common::parse_json_file(dir / "annotations.json");
    REQUIRE(annotations.ok());
    CHECK(annotations.value()["layer"] == "purify");
    REQUIRE(annotations.value()["items"].is_array());
    bool has_content = false;
    for (const auto& item : annotations.value()["items"]) {
        CHECK(item["image"] == "page_001.purified.png");
        if (item["kind"] == "content") {
            has_content = true;
            CHECK(item["color"] == "#00FF66");
        }
    }
    CHECK(has_content);

    const auto purified = common::decode_image(dir / "page_001.purified.png");
    REQUIRE(purified.ok());
    CHECK(purified.value().width == set_result.value().pages.front().image.width);
    CHECK(purified.value().height == set_result.value().pages.front().image.height);
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
}

TEST_CASE("dump: 拼接页写 purified + stitch，annotations 含 seam/mask", "[purify][dump]") {
    const auto page = make_tall_page(300, 400);
    auto top = crop_copy(page, common::Rect{0, 0, 300, 260});
    fill_rect(top, common::Rect{0, 0, 300, 20}, 0, 0, 0);
    std::vector<common::Image> frames{top, crop_copy(page, common::Rect{0, 180, 300, 220})};
    const auto set_result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), default_options());
    REQUIRE(set_result.ok());
    REQUIRE(set_result.value().pages.size() == 1);
    const auto dir = make_temp_dir("dump_v");
    purify::dump(set_result.value(), common::DumpOptions{dir, true, true});
    CHECK(exists(dir, "page_001.purified.png"));
    CHECK_FALSE(exists(dir, "page_001.before.png"));
    CHECK_FALSE(exists(dir, "page_001.after.png"));
    CHECK_FALSE(exists(dir, "page_001.mask.png"));
    CHECK(exists(dir, "page_001.stitch.png"));

    const auto annotations = common::parse_json_file(dir / "annotations.json");
    REQUIRE(annotations.ok());
    bool has_seam = false;
    bool has_mask = false;
    bool has_content = false;
    for (const auto& item : annotations.value()["items"]) {
        if (item["kind"] == "seam") {
            has_seam = true;
            CHECK(item["color"] == "#FFD400");
        }
        if (item["kind"] == "mask") {
            has_mask = true;
            CHECK(item["color"] == "#FF00FF");
        }
        if (item["kind"] == "content") {
            has_content = true;
        }
    }
    CHECK(has_seam);
    CHECK(has_mask);
    CHECK(has_content);

    const auto purified = common::decode_image(dir / "page_001.purified.png");
    REQUIRE(purified.ok());
    CHECK(purified.value().width > 0);
    CHECK(purified.value().height > 0);
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
}

TEST_CASE("dump: 同输入两跑 PNG/JSON 逐字节一致", "[purify][dump]") {
    const auto image = make_music_page(320, 240);
    const auto set_result =
        purify::purify(image, profile_of(recognition::InputClass::kP), default_options());
    REQUIRE(set_result.ok());
    const auto dir = make_temp_dir("dump_hash");
    const common::DumpOptions options{dir, true, true};
    purify::dump(set_result.value(), options);
    const auto first_purified = read_file_bytes(dir / "page_001.purified.png");
    const auto first_json = read_file_bytes(dir / "annotations.json");
    REQUIRE_FALSE(first_purified.empty());
    REQUIRE_FALSE(first_json.empty());
    purify::dump(set_result.value(), options);
    CHECK(read_file_bytes(dir / "page_001.purified.png") == first_purified);
    CHECK(read_file_bytes(dir / "annotations.json") == first_json);
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
}
