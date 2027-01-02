// A8/A9：write_review 的公开统计、JSON/PNG 分级写出、未知 kind 报错与写失败注入。
#include <algorithm>
#include <filesystem>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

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

common::Image colored_page(int width, int height) {
    common::Image image = aiaomr::test_support::blank_rgb(width, height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = static_cast<uint8_t>((x * 17 + y * 3) % 256);
            pixel[1] = static_cast<uint8_t>((x * 5 + y * 11) % 256);
            pixel[2] = static_cast<uint8_t>((x * 7 + y * 13) % 256);
        }
    }
    return image;
}

common::Image gray_page(int width, int height) {
    common::Image image = aiaomr::test_support::make_image(width, height, 1, 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            image.pixel(x, y)[0] = static_cast<uint8_t>((x * 9 + y * 5) % 256);
        }
    }
    return image;
}

common::ReviewDoc moving_test_doc() {
    common::ReviewDoc doc;
    doc.layer = "measure";
    common::ReviewPage rgb_page;
    rgb_page.file = "page_001.measure.review.png";
    rgb_page.image = colored_page(48, 32);
    rgb_page.draw_legend = false;
    rgb_page.footer = "page=001 layer=measure";
    rgb_page.items.push_back(common::ReviewItem{"measure", common::Rect{4, 5, 10, 8}, "#FF00FF",
                                                "M1", std::nullopt, std::nullopt});
    doc.pages.push_back(std::move(rgb_page));
    common::ReviewPage gray_page_item;
    gray_page_item.file = "page_002.measure.review.png";
    gray_page_item.image = gray_page(40, 28);
    gray_page_item.items.push_back(common::ReviewItem{"measure", common::Rect{2, 3, 9, 7},
                                                      "#00AAFF", "M2", std::nullopt, std::nullopt});
    doc.pages.push_back(std::move(gray_page_item));
    return doc;
}

std::vector<fs::path> sorted_regular_files(const fs::path& root) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file()) {
            files.push_back(fs::relative(entry.path(), root));
        }
    }
    std::sort(files.begin(), files.end());
    return files;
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

TEST_CASE("review annotations: 可选几何字段有则写、保持 v1", "[common][review][annotations]") {
    ScratchDir dir("aiaomr_common_review_write_tmp/geometry");
    common::ReviewDoc doc;
    doc.layer = "measure";
    common::ReviewPage page;
    page.file = "page_001.measure.review.png";
    page.image = white_image(80, 60);
    page.draw_legend = false;
    common::ReviewItem head{
        "staff_ellipse", common::Rect{20, 15, 12, 8}, "#FF00FF", "", std::nullopt, std::nullopt};
    head.ellipse_axes = common::PointF{14.0f, 7.5f};
    head.angle_deg = -12.5;
    page.items.push_back(head);
    common::ReviewItem beam{"beam",      common::Rect{4, 4, 20, 6}, "#C77DFF", "", std::nullopt,
                            std::nullopt};
    beam.quad =
        std::array<common::PointF, 4>{common::PointF{4.0f, 4.0f}, common::PointF{24.0f, 4.0f},
                                      common::PointF{24.0f, 10.0f}, common::PointF{4.0f, 10.0f}};
    page.items.push_back(beam);
    common::ReviewItem flag{"flag",      common::Rect{2, 2, 4, 4}, "#F48FB1", "", std::nullopt,
                            std::nullopt};
    flag.polyline = {common::PointF{2.0f, 2.0f}, common::PointF{6.0f, 6.0f}};
    flag.points = {common::PointF{2.0f, 2.0f}, common::PointF{5.0f, 6.0f}};
    page.items.push_back(flag);
    doc.pages.push_back(std::move(page));
    REQUIRE(common::write_review(doc, dir, common::ReviewWriteOptions{false, true}).ok());
    const auto parsed = common::parse_json_file(dir / "annotations.json");
    REQUIRE(parsed.ok());
    const auto& root = parsed.value();
    CHECK(root.at("schema_version") == 1);
    const auto& items = root.at("items");
    REQUIRE(items.size() == 3);
    CHECK(items[0].at("ellipse_axes") == common::Json::array({14.0, 7.5}));
    CHECK(items[0].at("angle_deg") == -12.5);
    CHECK_FALSE(items[0].contains("quad"));
    CHECK_FALSE(items[0].contains("polyline"));
    CHECK_FALSE(items[0].contains("points"));
    REQUIRE(items[1].at("quad").size() == 4);
    CHECK(items[1].at("quad")[2] == common::Json::array({24.0, 10.0}));
    CHECK_FALSE(items[1].contains("ellipse_axes"));
    CHECK_FALSE(items[1].contains("angle_deg"));
    CHECK(items[2].at("polyline") ==
          common::Json::array({common::Json::array({2.0, 2.0}), common::Json::array({6.0, 6.0})}));
    CHECK(items[2].at("points") ==
          common::Json::array({common::Json::array({2.0, 2.0}), common::Json::array({5.0, 6.0})}));
}

TEST_CASE("review 低置信视觉：confidence < 0.60 画黄色虚线框，等于阈值不画",
          "[common][review][confidence]") {
    const auto render = [](const fs::path& dir, double confidence) {
        common::ReviewDoc doc;
        doc.layer = "measure";
        common::ReviewPage page;
        page.file = "page_001.measure.review.png";
        page.image = white_image(80, 60);
        page.draw_legend = false;
        page.items.push_back(common::ReviewItem{"row_label", common::Rect{10, 10, 40, 30},
                                                "#FFD400", "", confidence, std::nullopt});
        doc.pages.push_back(std::move(page));
        REQUIRE(common::write_review(doc, dir).ok());
        const auto decoded = common::decode_image(dir / "page_001.measure.review.png");
        REQUIRE(decoded.ok());
        const common::Image& image = decoded.value();
        int total = 0;
        int top = 0;
        int bottom = 0;
        int left = 0;
        int right = 0;
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const std::uint8_t* pixel = image.pixel(x, y);
                const bool ink = pixel[0] < 250 || pixel[1] < 250 || pixel[2] < 250;
                if (!ink) {
                    continue;
                }
                ++total;
                if (y >= 10 && y <= 11) {
                    ++top;
                }
                if (y >= 38 && y <= 39) {
                    ++bottom;
                }
                if (x >= 10 && x <= 11) {
                    ++left;
                }
                if (x >= 48 && x <= 49) {
                    ++right;
                }
            }
        }
        return std::tuple<int, int, int, int, int>{total, top, bottom, left, right};
    };
    ScratchDir low_dir("aiaomr_common_review_write_tmp/low_conf");
    const auto [total, top, bottom, left, right] = render(low_dir, 0.59);
    CHECK(total > 0);
    CHECK(top > 0);
    CHECK(bottom > 0);
    CHECK(left > 0);
    CHECK(right > 0);
    const auto parsed = common::parse_json_file(low_dir / "annotations.json");
    REQUIRE(parsed.ok());
    CHECK(parsed.value().at("items")[0].at("confidence") == 0.59);
    ScratchDir at_dir("aiaomr_common_review_write_tmp/low_conf_at");
    CHECK(std::get<0>(render(at_dir, 0.60)) == 0);
}

TEST_CASE("A9: write_review_moving 与 write_review 输出逐字节一致并消费页图",
          "[common][review][dump]") {
    ScratchDir dir("aiaomr_common_review_write_tmp/moving");
    common::ReviewDoc reference = moving_test_doc();
    common::ReviewDoc moving = reference;
    // 两个目录的末级名相同，annotations.json 的 stage_dir 才能逐字节一致。
    const fs::path reference_dir = dir / "reference" / "measure";
    const fs::path moving_dir = dir / "moving" / "measure";
    const auto reference_written = common::write_review(reference, reference_dir);
    const auto moving_written = common::write_review_moving(moving, moving_dir);
    REQUIRE(reference_written.ok());
    REQUIRE(moving_written.ok());
    CHECK(reference_written.value().pages == 2);
    CHECK(moving_written.value().pages == 2);
    // 消费式写盘释放页图像素（保留尺寸供 annotations 使用）；普通写盘不动调用方页图。
    CHECK(reference.pages[0].image.pixels.size() == 48U * 32U * 3U);
    CHECK(moving.pages[0].image.pixels.empty());
    CHECK(moving.pages[1].image.pixels.empty());
    CHECK(moving.pages[0].image.width == 48);
    CHECK(moving.pages[0].image.height == 32);
    const std::vector<fs::path> reference_files = sorted_regular_files(reference_dir);
    const std::vector<fs::path> moving_files = sorted_regular_files(moving_dir);
    REQUIRE(reference_files.size() == moving_files.size());
    for (std::size_t index = 0; index < reference_files.size(); ++index) {
        CHECK(reference_files[index] == moving_files[index]);
        CHECK(aiaomr::test_support::read_bytes(reference_dir / reference_files[index]) ==
              aiaomr::test_support::read_bytes(moving_dir / moving_files[index]));
    }
}
