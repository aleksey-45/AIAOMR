// A8/A9：write_review 的公开统计、JSON/PNG 分级写出、未知 kind 报错与写失败注入。
#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"
#include "catch_amalgamated.hpp"
#include "image.hpp"
#include "io.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;

using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::white_image;
using aiaomr::test_support::write_text;

namespace {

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

TEST_CASE("A9: images=false 只写 annotations.json，不渲染不落 PNG", "[common][review][dump]") {
    ScratchDir dir("aiaomr_common_review_write_tmp/json_only");
    const common::ReviewDoc doc = doc_with_item("measure", "page_001.measure.review.png");
    const auto written = common::write_review(doc, dir, common::ReviewWriteOptions{false, true});
    REQUIRE(written.ok());
    CHECK(written.value().pages == 0);
    CHECK_FALSE(fs::exists(dir / "page_001.measure.review.png"));
    REQUIRE(fs::is_regular_file(dir / "annotations.json"));
    const auto parsed = common::parse_json_file(dir / "annotations.json");
    REQUIRE(parsed.ok());
    CHECK(parsed.value()["layer"] == "measure");
    REQUIRE(parsed.value()["items"].size() == 1);
    CHECK(parsed.value()["items"][0]["kind"] == "measure");
    CHECK(parsed.value()["items"][0]["label"] == "M1");
}

TEST_CASE("A9: 未知 item.kind 明确报错且不落盘", "[common][review][error]") {
    // 注意：只清理父目录，目标目录必须保持不存在，才能验证失败不落盘。
    ScratchDir root("aiaomr_common_review_write_tmp/unknown_kind_root");
    const fs::path dir = root / "unknown_kind";
    const common::ReviewDoc doc = doc_with_item("bogus_kind", "page_001.measure.review.png");
    const auto written = common::write_review(doc, dir);
    REQUIRE_FALSE(written.ok());
    CHECK(written.error().code == common::ErrorCode::kToolError);
    CHECK(written.error().message.find("bogus_kind") != std::string::npos);
    CHECK_FALSE(fs::exists(dir));
}

TEST_CASE("A9: review 写失败可注入（目标是文件/PNG 路径被目录占用）", "[common][review][error]") {
    ScratchDir root("aiaomr_common_review_write_tmp/fault");

    SECTION("stage_dir 被同名文件占用") {
        const fs::path blocked = root / "blocked";
        REQUIRE(write_text(blocked, ""));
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

    SECTION("annotations.json 路径被目录占用：必须报错而不是返回成功 stats") {
        const fs::path dir = root / "annotations_blocked";
        fs::create_directories(dir / "annotations.json");
        const common::ReviewDoc doc = doc_with_item("measure", "page_001.measure.review.png");
        const auto written =
            common::write_review(doc, dir, common::ReviewWriteOptions{false, true});
        REQUIRE_FALSE(written.ok());
        CHECK(written.error().code == common::ErrorCode::kToolError);
        CHECK(written.error().message.find("annotations.json") != std::string::npos);
    }
}
