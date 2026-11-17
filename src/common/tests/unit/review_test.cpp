#include "catch_amalgamated.hpp"

#include <filesystem>
#include <fstream>

#include "aiaomr/common/api.hpp"

namespace {

aiaomr::common::Image make_white_image(int width, int height) {
    aiaomr::common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * height * 3, 255);
    return image;
}

}  // namespace

TEST_CASE("write_review writes png and annotations", "[common][review]") {
    const auto dir = std::filesystem::current_path() / "test_tmp" / "common_review";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    aiaomr::common::ReviewDoc doc;
    doc.layer = "recognition";
    aiaomr::common::ReviewPage page;
    page.file = "page_001.png";
    page.image = make_white_image(64, 48);
    page.footer = "page=001 layer=recognition scale=1.0";
    aiaomr::common::ReviewItem item;
    item.kind = "row_label";
    item.bbox = aiaomr::common::Rect{2, 2, 20, 10};
    item.color = "#FFFFFF";
    item.label = "class=P rows=staff>tab";
    page.items.push_back(item);
    doc.pages.push_back(std::move(page));

    const auto result = aiaomr::common::write_review(doc, dir);
    REQUIRE(result.ok());
    REQUIRE(std::filesystem::is_regular_file(dir / "page_001.png"));
    REQUIRE(std::filesystem::is_regular_file(dir / "annotations.json"));

    const auto json = aiaomr::common::parse_json_file(dir / "annotations.json");
    REQUIRE(json.ok());
    REQUIRE(json.value()["layer"] == "recognition");
    REQUIRE(json.value()["items"].size() == 1);
    REQUIRE(json.value()["items"][0]["kind"] == "row_label");
    REQUIRE(json.value()["items"][0]["bbox"].size() == 4);

    std::filesystem::remove_all(dir);
}

TEST_CASE("write_review rejects empty page image", "[common][review]") {
    aiaomr::common::ReviewDoc doc;
    doc.layer = "purify";
    aiaomr::common::ReviewPage page;
    page.file = "page_001.png";
    doc.pages.push_back(page);

    const auto dir = std::filesystem::current_path() / "test_tmp" / "common_review_empty";
    const auto result = aiaomr::common::write_review(doc, dir);
    REQUIRE_FALSE(result.ok());
    REQUIRE(result.error().code == aiaomr::common::ErrorCode::kImageInvalid);
}
