// M3-TAB：measure dump/review 导出测试（TAB-only schema、overlay、可 decode、两跑 hash 一致）。
#include <cmath>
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

test::CropSpec tab_spec() {
    test::CropSpec spec;
    spec.width = 520;
    spec.frets = {test::FretSpec{1, 100, 3, false}, test::FretSpec{2, 101, 5, false},
                  test::FretSpec{1, 300, 7, true}};
    return spec;
}

}  // namespace

TEST_CASE("measure dump: measure.json 只含 TAB 字段 + summary 计数", "[measure][dump]") {
    const std::vector<skeleton::MeasureCrop> crops =
        test::make_measure_crops(2, tab_spec());
    const measure::MeasureResult result = test::read_all(crops);
    REQUIRE(result.measures.size() == 2);
    const fs::path dir = test::make_temp_dir("dump_tab_basic");
    measure::dump(result, common::DumpOptions{dir, true, true});

    CHECK(test::file_exists(dir, "measure.json"));
    CHECK(test::file_exists(dir, "measure_001.overlay.png"));
    CHECK(test::file_exists(dir, "measure_002.overlay.png"));

    const auto parsed = common::parse_json_file(dir / "measure.json");
    REQUIRE(parsed.ok());
    const common::Json& json = parsed.value();
    CHECK(json["schema_version"] == 1);
    CHECK(json["layer"] == "measure");
    // 不再有时值/beat 字段。
    CHECK_FALSE(json.contains("beats"));
    CHECK(json["summary"]["cells"] == 2);
    CHECK(json["summary"]["columns"] == 4);   // 每格 2 列
    CHECK(json["summary"]["notes"] == 6);     // 每格 3 音
    CHECK(json["summary"]["abstained"] == 0);
    REQUIRE(json["measures"].size() == 2);
    const auto& first = json["measures"][0];
    CHECK(first["index"] == 1);
    CHECK_FALSE(first.contains("beats"));
    REQUIRE(first["columns"].is_array());
    REQUIRE(first["columns"].size() == 2);
    const auto& column = first["columns"][0];
    CHECK(column["x_ratio"].is_number());
    CHECK(column["x_ratio"].get<double>() >= 0.0);
    CHECK(column["x_ratio"].get<double>() <= 1.0);
    REQUIRE(column["notes"].size() == 2);   // 和弦
    CHECK(column["notes"][0].contains("string"));
    CHECK(column["notes"][0].contains("fret"));
    CHECK(column["notes"][0].contains("tied"));
    CHECK(column["notes"][0].contains("mute"));

    const auto overlay = common::decode_image(dir / "measure_001.overlay.png");
    REQUIRE(overlay.ok());
    CHECK(overlay.value().width == crops[0].image.width);
    CHECK(overlay.value().height == crops[0].image.height);
    CHECK(overlay.value().channels == 3);
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("measure dump: 同输入两跑 JSON/overlay 逐字节一致", "[measure][dump]") {
    const std::vector<skeleton::MeasureCrop> crops =
        test::make_measure_crops(1, tab_spec());
    const measure::MeasureResult result = test::read_all(crops);
    const fs::path dir = test::make_temp_dir("dump_tab_hash");
    const common::DumpOptions options{dir, true, true};
    measure::dump(result, options);
    const auto first_json = test::read_file_bytes(dir / "measure.json");
    const auto first_overlay = test::read_file_bytes(dir / "measure_001.overlay.png");
    REQUIRE_FALSE(first_json.empty());
    REQUIRE_FALSE(first_overlay.empty());
    measure::dump(result, options);
    CHECK(test::read_file_bytes(dir / "measure.json") == first_json);
    CHECK(test::read_file_bytes(dir / "measure_001.overlay.png") == first_overlay);
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("measure dump: overlay 画数字块框/列中心线，DumpOptions 可关 JSON/图像",
          "[measure][dump]") {
    const std::vector<skeleton::MeasureCrop> crops =
        test::make_measure_crops(1, tab_spec());
    const measure::MeasureResult result = test::read_all(crops);
    REQUIRE_FALSE(result.measures.front().columns.empty());
    REQUIRE_FALSE(result.measures.front().evidence.empty());
    const fs::path dir = test::make_temp_dir("dump_tab_overlay");
    measure::dump(result, common::DumpOptions{dir, true, true});
    const auto overlay = common::decode_image(dir / "measure_001.overlay.png");
    REQUIRE(overlay.ok());
    for (const measure::Evidence& evidence : result.measures.front().evidence) {
        const uint8_t* pixel = overlay.value().pixel(evidence.box.x, evidence.box.y);
        if (evidence.kind == "tab_digit") {
            CHECK(pixel[0] == 0xF2);
            CHECK(pixel[1] == 0x8C);
            CHECK(pixel[2] == 0x28);
        } else if (evidence.kind == "tab_tie") {
            CHECK(pixel[0] == 0x00);
            CHECK(pixel[1] == 0xAC);
            CHECK(pixel[2] == 0xC1);
        }
    }
    // 列中心线（#40A9FF）落在 TAB 弦带内：取首根弦线 y、列 x_ratio 对应像素。
    const measure::TabColumn& column = result.measures.front().columns.front();
    const int x = static_cast<int>(std::lround(static_cast<double>(column.x_ratio) *
                                               overlay.value().width));
    const int y = static_cast<int>(std::lround(result.frames.front().tab_lines.front()));
    const uint8_t* line_pixel = overlay.value().pixel(x, y);
    CHECK(line_pixel[0] == 0x40);
    CHECK(line_pixel[1] == 0xA9);
    CHECK(line_pixel[2] == 0xFF);
    std::error_code ignored;
    fs::remove_all(dir, ignored);

    SECTION("只要 JSON") {
        const fs::path only_json = test::make_temp_dir("dump_tab_json_only");
        measure::dump(result, common::DumpOptions{only_json, false, true});
        CHECK(test::file_exists(only_json, "measure.json"));
        CHECK_FALSE(test::file_exists(only_json, "measure_001.overlay.png"));
        fs::remove_all(only_json, ignored);
    }
    SECTION("只要图像") {
        const fs::path only_images = test::make_temp_dir("dump_tab_images_only");
        measure::dump(result, common::DumpOptions{only_images, true, false});
        CHECK_FALSE(test::file_exists(only_images, "measure.json"));
        CHECK(test::file_exists(only_images, "measure_001.overlay.png"));
        fs::remove_all(only_images, ignored);
    }
}

TEST_CASE("measure review: annotations.measure.json 记 TAB 证据 + summary", "[measure][review]") {
    const std::vector<skeleton::MeasureCrop> crops = test::make_measure_crops(1, tab_spec());
    const measure::MeasureResult result = test::read_all(crops);
    const fs::path dir = test::make_temp_dir("review_tab_basic");
    measure::review_dump(result, common::DumpOptions{dir, true, true});

    CHECK(test::file_exists(dir, "measure.json"));
    CHECK(test::file_exists(dir, "measure_001.overlay.png"));
    CHECK(test::file_exists(dir, "annotations.measure.json"));

    const auto parsed = common::parse_json_file(dir / "annotations.measure.json");
    REQUIRE(parsed.ok());
    const common::Json& json = parsed.value();
    CHECK(json["schema_version"] == 1);
    CHECK(json["layer"] == "measure");
    CHECK(json["images_written"] == true);
    CHECK(json["summary"]["cells"] == 1);
    CHECK(json["summary"]["columns"] == 2);
    CHECK(json["summary"]["notes"] == 3);
    CHECK(json["summary"]["abstained"] == 0);
    REQUIRE(json["items"].is_array());
    REQUIRE(json["items"].size() == 3);   // 3 个数字块证据
    for (const auto& item : json["items"]) {
        CHECK(item["image"] == "measure_001.overlay.png");
        CHECK((item["kind"] == "tab_digit" || item["kind"] == "tab_tie"));
        CHECK(item["measure"] == 1);
        CHECK_FALSE(item["label"].get<std::string>().empty());
        CHECK(item["bbox"].is_array());
        CHECK(item["bbox"].size() == 4);
    }
    // 审核材料必须可复现。
    const auto first_annotations = test::read_file_bytes(dir / "annotations.measure.json");
    measure::review_dump(result, common::DumpOptions{dir, true, true});
    CHECK(test::read_file_bytes(dir / "annotations.measure.json") == first_annotations);
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}
