// A8/A9：write_review 的公开统计、JSON/PNG 分级写出、未知 kind 报错与写失败注入。
#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"
#include "catch_amalgamated.hpp"
#include "image.hpp"
#include "io.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;

using aiaomr::test_support::read_text;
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

TEST_CASE("A9: append_annotations 逐窗追加与整批写出逐字节一致", "[common][review][append]") {
    ScratchDir root("aiaomr_common_review_write_tmp/append");
    // 同 basename：annotations.json 的 stage_dir 取目录名，整批与逐窗才能逐字节对比。
    const fs::path batch_dir = root / "batch" / "review";
    const fs::path append_dir = root / "append" / "review";
    const common::ReviewDoc first = doc_with_item("measure", "page_001.measure.review.png");
    common::ReviewDoc second = doc_with_item("measure", "page_002.measure.review.png");
    second.pages[0].items[0].label = "M2";
    common::ReviewDoc batch = first;
    batch.pages.push_back(second.pages[0]);

    REQUIRE(common::write_review(batch, batch_dir, common::ReviewWriteOptions{false, true}).ok());
    // 第一窗覆盖写，后续窗追加合并。
    REQUIRE(common::write_review(first, append_dir, common::ReviewWriteOptions{false, true}).ok());
    REQUIRE(common::write_review(second, append_dir, common::ReviewWriteOptions{false, true, true})
                .ok());

    REQUIRE(fs::is_regular_file(batch_dir / "annotations.json"));
    REQUIRE(fs::is_regular_file(append_dir / "annotations.json"));
    CHECK(read_text(append_dir / "annotations.json") == read_text(batch_dir / "annotations.json"));
    const auto parsed = common::parse_json_file(append_dir / "annotations.json");
    REQUIRE(parsed.ok());
    REQUIRE(parsed.value()["items"].size() == 2);
    CHECK(parsed.value()["items"][0]["label"] == "M1");
    CHECK(parsed.value()["items"][1]["label"] == "M2");
}

TEST_CASE("A9: append_annotations 保留既有 header，缺文件按覆盖写、append=false 覆盖旧文件",
          "[common][review][append]") {
    ScratchDir dir("aiaomr_common_review_write_tmp/append_header");
    const common::ReviewDoc measure_doc = doc_with_item("measure", "page_001.measure.review.png");
    // 缺文件：append=true 与普通写相同（写本次 doc 的 header）。
    REQUIRE(
        common::write_review(measure_doc, dir, common::ReviewWriteOptions{false, true, true}).ok());
    // 已有文件：保留前窗 header（layer/stage_dir），只追加 items。
    common::ReviewDoc crop_doc = doc_with_item("crop", "page_002.crop.review.png");
    crop_doc.layer = "crop";
    REQUIRE(
        common::write_review(crop_doc, dir, common::ReviewWriteOptions{false, true, true}).ok());
    auto parsed = common::parse_json_file(dir / "annotations.json");
    REQUIRE(parsed.ok());
    CHECK(parsed.value()["layer"] == "measure");
    CHECK(parsed.value()["stage_dir"] == dir.path().filename().string());
    REQUIRE(parsed.value()["items"].size() == 2);
    CHECK(parsed.value()["items"][1]["image"] == "page_002.crop.review.png");
    // append=false 恢复覆盖写：只留本次 doc 的 header/items。
    REQUIRE(common::write_review(crop_doc, dir, common::ReviewWriteOptions{false, true}).ok());
    parsed = common::parse_json_file(dir / "annotations.json");
    REQUIRE(parsed.ok());
    CHECK(parsed.value()["layer"] == "crop");
    REQUIRE(parsed.value()["items"].size() == 1);
}

TEST_CASE("A9: append_annotations 既有 annotations 损坏/非对象报 kToolError 且不覆盖",
          "[common][review][append][error]") {
    const std::string bad_cases[] = {
        "{not json",
        "[]",
        "{\"layer\":\"purify\"}",
        "{\"items\":5}",
    };
    const common::ReviewDoc doc = doc_with_item("measure", "page_001.measure.review.png");
    int index = 0;
    for (const std::string& bad : bad_cases) {
        ScratchDir dir("aiaomr_common_review_write_tmp/append_bad_" + std::to_string(index++));
        REQUIRE(write_text(dir / "annotations.json", bad));
        const auto written =
            common::write_review(doc, dir, common::ReviewWriteOptions{false, true, true});
        REQUIRE_FALSE(written.ok());
        CHECK(written.error().code == common::ErrorCode::kToolError);
        CHECK(written.error().message.find("annotations.json") != std::string::npos);
        CHECK(read_text(dir / "annotations.json") == bad);
    }
}
