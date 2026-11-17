// M3a：measure dump/review 导出测试（文件、schema、可 decode、两跑 hash 一致）。
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../synthetic_page.hpp"
#include "../test_helpers.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;
namespace fs = std::filesystem;

namespace {

skeleton::SkeletonResult skeleton_of(std::vector<skeleton::MeasureCrop> crops) {
    skeleton::SkeletonResult skeleton;
    skeleton.measures = std::move(crops);
    return skeleton;
}

}  // namespace

TEST_CASE("measure dump: 写 measure.json + overlay，schema 与 abstain 语义正确",
          "[measure][dump]") {
    const std::vector<skeleton::MeasureCrop> crops = test::make_measure_crops(3, test::CropSpec{});
    const measure::MeasureResult result = test::read_all(crops);
    REQUIRE(result.measures.size() == 3);
    const fs::path dir = test::make_temp_dir("dump_basic");
    measure::dump(skeleton_of(crops), result, common::DumpOptions{dir, true, true});

    CHECK(test::file_exists(dir, "measure.json"));
    CHECK(test::file_exists(dir, "measure_001.overlay.png"));
    CHECK(test::file_exists(dir, "measure_002.overlay.png"));
    CHECK(test::file_exists(dir, "measure_003.overlay.png"));
    CHECK_FALSE(test::file_exists(dir, "measure_004.overlay.png"));

    const auto parsed = common::parse_json_file(dir / "measure.json");
    REQUIRE(parsed.ok());
    const common::Json& json = parsed.value();
    CHECK(json["schema_version"] == 1);
    CHECK(json["layer"] == "measure");
    REQUIRE(json.contains("summary"));
    CHECK(json["summary"]["measures"] == 3);
    CHECK(json["summary"]["beats"] == 0);
    CHECK(json["summary"]["notes"] == 0);
    CHECK(json["summary"]["abstained"] == 3);
    REQUIRE(json["measures"].is_array());
    REQUIRE(json["measures"].size() == 3);
    int expected_index = 0;
    for (const auto& item : json["measures"]) {
        ++expected_index;
        CHECK(item["index"] == expected_index);
        CHECK(item["expanded_index"] == expected_index);
        CHECK(item["beats"].is_array());
        CHECK(item["beats"].empty());
        CHECK(item["evidence"].is_array());
        CHECK(item["evidence"].empty());
        CHECK(item["abstain"]["reason"] == "not_implemented");
    }

    const auto overlay = common::decode_image(dir / "measure_002.overlay.png");
    REQUIRE(overlay.ok());
    CHECK(overlay.value().width == crops[1].image.width);
    CHECK(overlay.value().height == crops[1].image.height);
    CHECK(overlay.value().channels == 3);
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("measure dump: 同输入两跑 JSON/overlay 逐字节一致", "[measure][dump]") {
    const std::vector<skeleton::MeasureCrop> crops = test::make_measure_crops(2, test::CropSpec{});
    const measure::MeasureResult result = test::read_all(crops);
    const skeleton::SkeletonResult skeleton = skeleton_of(crops);
    const fs::path dir = test::make_temp_dir("dump_hash");
    const common::DumpOptions options{dir, true, true};
    measure::dump(skeleton, result, options);
    const auto first_json = test::read_file_bytes(dir / "measure.json");
    const auto first_overlay = test::read_file_bytes(dir / "measure_001.overlay.png");
    REQUIRE_FALSE(first_json.empty());
    REQUIRE_FALSE(first_overlay.empty());
    measure::dump(skeleton, result, options);
    CHECK(test::read_file_bytes(dir / "measure.json") == first_json);
    CHECK(test::read_file_bytes(dir / "measure_001.overlay.png") == first_overlay);
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("measure dump: DumpOptions 控制 JSON/图像输出", "[measure][dump]") {
    const std::vector<skeleton::MeasureCrop> crops = test::make_measure_crops(1, test::CropSpec{});
    const measure::MeasureResult result = test::read_all(crops);
    const skeleton::SkeletonResult skeleton = skeleton_of(crops);
    SECTION("只要 JSON") {
        const fs::path dir = test::make_temp_dir("dump_json_only");
        measure::dump(skeleton, result, common::DumpOptions{dir, false, true});
        CHECK(test::file_exists(dir, "measure.json"));
        CHECK_FALSE(test::file_exists(dir, "measure_001.overlay.png"));
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }
    SECTION("只要图像") {
        const fs::path dir = test::make_temp_dir("dump_images_only");
        measure::dump(skeleton, result, common::DumpOptions{dir, true, false});
        CHECK_FALSE(test::file_exists(dir, "measure.json"));
        CHECK(test::file_exists(dir, "measure_001.overlay.png"));
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }
}

TEST_CASE("measure review: 平铺写 overlay + annotations.measure.json（弃权记录）",
          "[measure][review]") {
    const std::vector<skeleton::MeasureCrop> crops = test::make_measure_crops(2, test::CropSpec{});
    const measure::MeasureResult result = test::read_all(crops);
    const skeleton::SkeletonResult skeleton = skeleton_of(crops);
    const fs::path dir = test::make_temp_dir("review_basic");
    measure::review_dump(skeleton, result, common::DumpOptions{dir, true, true});

    CHECK(test::file_exists(dir, "measure.json"));
    CHECK(test::file_exists(dir, "measure_001.overlay.png"));
    CHECK(test::file_exists(dir, "measure_002.overlay.png"));
    CHECK(test::file_exists(dir, "annotations.measure.json"));

    const auto parsed = common::parse_json_file(dir / "annotations.measure.json");
    REQUIRE(parsed.ok());
    const common::Json& json = parsed.value();
    CHECK(json["schema_version"] == 1);
    CHECK(json["layer"] == "measure");
    CHECK(json["images_written"] == true);
    CHECK(json["scale"] == 1.0);
    REQUIRE(json["items"].is_array());
    REQUIRE(json["items"].size() == 2);
    int expected_measure = 0;
    for (const auto& item : json["items"]) {
        ++expected_measure;
        char expected_image[48];
        std::snprintf(expected_image, sizeof(expected_image), "measure_%03d.overlay.png",
                      expected_measure);
        CHECK(item["image"] == expected_image);
        CHECK(item["kind"] == "abstain");
        CHECK(item["color"] == "#FF3B30");
        CHECK(item["reason"] == "not_implemented");
        CHECK(item["measure"] == expected_measure);
        CHECK(item["label"] == "abstain not_implemented");
        CHECK(item["bbox"].is_array());
        CHECK(item["bbox"].size() == 4);
        CHECK(item["confidence"].is_null());
    }

    const auto overlay = common::decode_image(dir / "measure_001.overlay.png");
    REQUIRE(overlay.ok());
    CHECK(overlay.value().width == crops[0].image.width);
    CHECK(overlay.value().height == crops[0].image.height);

    // 审核材料必须可复现。
    const auto first_annotations = test::read_file_bytes(dir / "annotations.measure.json");
    measure::review_dump(skeleton, result, common::DumpOptions{dir, true, true});
    CHECK(test::read_file_bytes(dir / "annotations.measure.json") == first_annotations);
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}
