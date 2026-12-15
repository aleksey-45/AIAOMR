// A8/A9：write_review 的公开统计、JSON/PNG 分级写出、未知 kind 报错与写失败注入。
#include <filesystem>
#include <fstream>
#include <string>

#include "aiaomr/common/api.hpp"
#include "catch_amalgamated.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;

namespace {

fs::path scratch_dir() {
    const fs::path dir = fs::current_path() / "aiaomr_common_review_write_tmp";
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir, ignored);
    return dir;
}

common::Image white_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * height * 3, 255);
    return image;
}

common::ReviewDoc doc_with_item(const std::string& kind, const std::string& file) {
    common::ReviewDoc doc;
    doc.layer = "measure";
    common::ReviewPage page;
    page.file = file;
    page.image = white_image(32, 24);
    page.draw_legend = false;
    page.footer = "page=001 layer=measure";
    page.items.push_back(common::ReviewItem{kind, common::Rect{4, 5, 10, 8}, "#FF00FF", "M1",
                                            std::nullopt, std::nullopt});
    doc.pages.push_back(std::move(page));
    return doc;
}

} // namespace

TEST_CASE("A8: write_review 返回本次渲染统计且不跨调用累计", "[common][review][stats]") {
    const fs::path dir = scratch_dir() / "stats";
    const common::ReviewDoc doc = doc_with_item("measure", "page_001.measure.review.png");

    const auto first = common::write_review(doc, dir);
    REQUIRE(first.ok());
    CHECK(first.value().pages == 1);
    CHECK(first.value().total_ms > 0.0);
    CHECK(fs::is_regular_file(dir / "page_001.measure.review.png"));
    CHECK(fs::is_regular_file(dir / "annotations.json"));

    // 第二次只写 JSON：不渲染、不累计上一次的统计（没有进程级全局计数）。
    const auto second =
        common::write_review(doc, dir / "json_only", common::ReviewWriteOptions{false, true});
    REQUIRE(second.ok());
    CHECK(second.value().pages == 0);
    CHECK(second.value().total_ms == 0.0);

    // 第三次再渲染：统计只反映本次，不会是 3 页/两次之和。
    const auto third = common::write_review(doc, dir / "again");
    REQUIRE(third.ok());
    CHECK(third.value().pages == 1);
    CHECK(third.value().total_ms > 0.0);
}

TEST_CASE("A9: images=false 只写 annotations.json，不渲染不落 PNG", "[common][review][dump]") {
    const fs::path dir = scratch_dir() / "json_only";
    const common::ReviewDoc doc = doc_with_item("measure", "page_001.measure.review.png");
    const auto written = common::write_review(doc, dir, common::ReviewWriteOptions{false, true});
    REQUIRE(written.ok());
    CHECK(written.value().pages == 0);
    CHECK(written.value().total_ms == 0.0);
    CHECK_FALSE(fs::exists(dir / "page_001.measure.review.png"));
    REQUIRE(fs::is_regular_file(dir / "annotations.json"));
    const auto parsed = common::parse_json_file(dir / "annotations.json");
    REQUIRE(parsed.ok());
    CHECK(parsed.value()["layer"] == "measure");
    REQUIRE(parsed.value()["items"].size() == 1);
    CHECK(parsed.value()["items"][0]["kind"] == "measure");
    CHECK(parsed.value()["items"][0]["label"] == "M1");
}

TEST_CASE("A9: annotations=false 只写 PNG，不写 annotations.json", "[common][review][dump]") {
    const fs::path dir = scratch_dir() / "png_only";
    const common::ReviewDoc doc = doc_with_item("measure", "page_001.measure.review.png");
    const auto written = common::write_review(doc, dir, common::ReviewWriteOptions{true, false});
    REQUIRE(written.ok());
    CHECK(written.value().pages == 1);
    CHECK(fs::is_regular_file(dir / "page_001.measure.review.png"));
    CHECK_FALSE(fs::exists(dir / "annotations.json"));
}

TEST_CASE("A9: signature_* 与 time_signature 属于已知 kind", "[common][review][dispatch]") {
    const fs::path dir = scratch_dir() / "signature";
    for (const std::string& kind :
         {"signature_clef", "signature_key", "signature_time", "time_signature"}) {
        common::ReviewDoc doc = doc_with_item(kind, "page_001.measure.review.png");
        const auto written = common::write_review(doc, dir / kind);
        REQUIRE(written.ok());
        CHECK(written.value().pages == 1);
    }
}

TEST_CASE("A9: 未知 item.kind 明确报错且不落盘", "[common][review][error]") {
    const fs::path dir = scratch_dir() / "unknown_kind";
    const common::ReviewDoc doc = doc_with_item("bogus_kind", "page_001.measure.review.png");
    const auto written = common::write_review(doc, dir);
    REQUIRE_FALSE(written.ok());
    CHECK(written.error().code == common::ErrorCode::kToolError);
    CHECK(written.error().message.find("bogus_kind") != std::string::npos);
    CHECK_FALSE(fs::exists(dir));
}

TEST_CASE("A9: review 写失败可注入（目标是文件/PNG 路径被目录占用）", "[common][review][error]") {
    const fs::path root = scratch_dir() / "fault";
    fs::create_directories(root);

    SECTION("stage_dir 被同名文件占用") {
        const fs::path blocked = root / "blocked";
        {
            std::ofstream file(blocked);
        }
        const common::ReviewDoc doc = doc_with_item("measure", "page_001.measure.review.png");
        const auto written = common::write_review(doc, blocked);
        REQUIRE_FALSE(written.ok());
        CHECK(written.error().code == common::ErrorCode::kToolError);
        CHECK(fs::is_regular_file(blocked));
    }

    SECTION("目标 PNG 路径被目录占用") {
        const fs::path dir = root / "png_blocked";
        fs::create_directories(dir / "page_001.measure.review.png");
        const common::ReviewDoc doc = doc_with_item("measure", "page_001.measure.review.png");
        const auto written = common::write_review(doc, dir);
        REQUIRE_FALSE(written.ok());
        CHECK(written.error().code == common::ErrorCode::kToolError);
        CHECK(written.error().message.find("png") != std::string::npos);
    }
}
