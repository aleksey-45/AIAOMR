// task-8：多 staff 行 review 必须画全部 kept staff 行，且每行用各自 row-local 符号 + skeleton
// MeasureRow.box 页面帧，不能只画 target（钢琴下谱表只有 header 框没有品红符头）。
#include <array>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "image.hpp"
#include "io.hpp"
#include "review/review_page.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;
namespace measure = aiaomr::measure;
namespace purify = aiaomr::purify;
namespace skeleton = aiaomr::skeleton;

using aiaomr::test_support::ScratchDir;
using aiaomr::test_support::white_image;

namespace {

purify::PurifiedSet two_staff_page() {
    purify::PurifiedSet set;
    purify::PurifiedPage page;
    page.index = 0;
    page.image = white_image(120, 80);
    page.source_id = "page_001.png";
    set.pages.push_back(std::move(page));
    set.report.cls = purify::PurifyClass::kP;
    return set;
}

// 默认 crop.box={0,0,120,80}；top row box={4,4,60,30}（target，staff_local_box 指向它），
// bottom row box={4,36,60,30}；两行符号都在各自 row-local 帧。
skeleton::SkeletonResult two_row_skeleton(common::Rect crop_box = common::Rect{0, 0, 120, 80}) {
    skeleton::SkeletonResult result;
    skeleton::MeasureCrop crop;
    crop.index = 1;
    crop.system = 1;
    crop.page = 0;
    crop.deg = 10.0f;
    crop.box = crop_box;
    skeleton::MeasureRow top;
    top.kind = skeleton::RowKind::kStaff;
    top.row_index = 0;
    top.staff = 0;
    top.target = true;
    top.lines = {8.0f, 12.0f, 16.0f, 20.0f, 24.0f};
    top.box = common::Rect{crop_box.x + 4, crop_box.y + 4, 60, 30};
    top.local_box = common::Rect{4, 4, 60, 30};
    skeleton::MeasureRow bottom;
    bottom.kind = skeleton::RowKind::kStaff;
    bottom.row_index = 1;
    bottom.staff = 1;
    bottom.target = false;
    bottom.lines = {8.0f, 12.0f, 16.0f, 20.0f, 24.0f};
    bottom.box = common::Rect{crop_box.x + 4, crop_box.y + 36, 60, 30};
    bottom.local_box = common::Rect{4, 36, 60, 30};
    crop.rows = {top, bottom};
    crop.staff_local_box = top.local_box;
    result.measures.push_back(std::move(crop));
    return result;
}

measure::StaffSymbols row_symbols(int head_x, int head_y, int stem_x, int stem_y) {
    measure::StaffSymbols symbols;
    symbols.index = 1;
    measure::NoteHead head;
    head.box = common::Rect{head_x, head_y, 8, 6};
    symbols.noteheads.push_back(head);
    measure::Stem stem;
    stem.box = common::Rect{stem_x, stem_y, 2, 14};
    symbols.stems.push_back(stem);
    return symbols;
}

bool has_item(const common::Json& items, const std::string& kind,
              const std::array<int, 4>& expected) {
    for (const common::Json& item : items) {
        if (item.at("kind").get<std::string>() != kind) {
            continue;
        }
        const auto& bbox = item.at("bbox");
        if (bbox.size() == 4 && bbox[0].get<int>() == expected[0] &&
            bbox[1].get<int>() == expected[1] && bbox[2].get<int>() == expected[2] &&
            bbox[3].get<int>() == expected[3]) {
            return true;
        }
    }
    return false;
}

int count_kind(const common::Json& items, const std::string& kind) {
    int count = 0;
    for (const common::Json& item : items) {
        if (item.at("kind").get<std::string>() == kind) {
            ++count;
        }
    }
    return count;
}

bool has_label(const common::Json& items, const std::string& kind, const std::string& label) {
    for (const common::Json& item : items) {
        if (item.at("kind").get<std::string>() == kind &&
            item.at("label").get<std::string>() == label) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_CASE("task-8: review 画全部 staff 行，各用自己 row frame", "[cli][review]") {
    ScratchDir root("cli_review_all_rows_tmp");
    const purify::PurifiedSet set = two_staff_page();
    skeleton::SkeletonResult skeleton = two_row_skeleton();
    measure::StaffSymbols target = row_symbols(10, 6, 8, 4); // + (4,4) -> ellipse [14,10,22,16]
    measure::StaffRowSymbols top;
    top.index = 1;
    top.row_index = 0;
    top.staff = 0;
    top.target = true;
    top.symbols = target;
    measure::StaffRowSymbols bottom;
    bottom.index = 1;
    bottom.row_index = 1;
    bottom.staff = 1;
    bottom.target = false;
    bottom.symbols = row_symbols(20, 8, 18, 5); // + (4,36) -> ellipse [24,44,32,50]
    const std::vector<measure::StaffRowSymbols> rows{top, bottom};
    const std::vector<measure::StaffSymbols> targets{target};

    SECTION("多行：target 与非目标行各画一次、各自 frame") {
        const fs::path dir = root / "multi";
        auto written = aiaomr::cli::write_page_review(set, &skeleton, nullptr, &targets, &rows,
                                                      aiaomr::cli::ReviewStage::kMeasure, dir, 0);
        REQUIRE(written.ok());
        const auto parsed =
            common::parse_json_file(dir / "json" / "annotations.measure.review.json");
        REQUIRE(parsed.ok());
        const common::Json& items = parsed.value().at("items");
        CHECK(count_kind(items, "staff_ellipse") == 2);
        CHECK(has_item(items, "staff_ellipse", {14, 10, 22, 16})); // top: frame (4,4)
        CHECK(has_item(items, "staff_ellipse", {24, 44, 32, 50})); // bottom: frame (4,36)
        // 符干也按行 frame 平移（不是只画 target）。
        CHECK(count_kind(items, "staff_line") == 2);
        CHECK(has_item(items, "staff_line", {12, 8, 14, 22}));
        CHECK(has_item(items, "staff_line", {22, 41, 24, 55}));
    }

    SECTION("单行/legacy 无 staff_rows：保持只画 target，目标帧不变") {
        const fs::path dir = root / "single";
        auto written = aiaomr::cli::write_page_review(set, &skeleton, nullptr, &targets, nullptr,
                                                      aiaomr::cli::ReviewStage::kMeasure, dir, 0);
        REQUIRE(written.ok());
        const auto parsed =
            common::parse_json_file(dir / "json" / "annotations.measure.review.json");
        REQUIRE(parsed.ok());
        const common::Json& items = parsed.value().at("items");
        CHECK(count_kind(items, "staff_ellipse") == 1);
        CHECK(has_item(items, "staff_ellipse", {14, 10, 22, 16}));
        CHECK(count_kind(items, "staff_line") == 1);
        CHECK(has_item(items, "staff_line", {12, 8, 14, 22}));
    }
}

TEST_CASE("task-17: review 标注非目标行 rests（crop 帧），目标行不重复", "[cli][review]") {
    ScratchDir root("cli_review_row_rests_tmp");
    const purify::PurifiedSet set = two_staff_page();
    // crop.box={20,10,90,70}：验证 rests 用整格裁片帧（+crop.box）而不是 row.box。
    skeleton::SkeletonResult skeleton = two_row_skeleton(common::Rect{20, 10, 90, 70});
    skeleton::MeasureCrop& crop = skeleton.measures.front();
    crop.printed = 9;
    crop.multi_rest_count = 8;
    measure::StaffSymbols target = row_symbols(10, 6, 8, 4);
    measure::StaffRowSymbols top;
    top.index = 1;
    top.row_index = 0;
    top.staff = 0;
    top.target = true;
    top.symbols = target;
    measure::StaffRowSymbols bottom;
    bottom.index = 1;
    bottom.row_index = 1;
    bottom.staff = 1;
    bottom.target = false;
    bottom.symbols = row_symbols(20, 8, 18, 5);

    measure::RestData target_rest;
    target_rest.index = 1;
    measure::StaffRest target_eighth;
    target_eighth.kind = measure::RestKind::kEighth;
    target_eighth.box = common::Rect{22, 12, 10, 18}; // + crop(20,10) -> pad1 [41,21,53,41]
    target_rest.rests.push_back(target_eighth);
    top.rests = target_rest; // 目标行 rests 即便存在也不能重复画

    measure::RestData bottom_rest;
    bottom_rest.index = 1;
    measure::StaffRest bottom_eighth;
    bottom_eighth.kind = measure::RestKind::kEighth;
    bottom_eighth.box =
        common::Rect{40, 48, 8, 14}; // crop 帧 -> page [60,58,68,72] -> pad [59,57,69,73]
    bottom_eighth.hook_boxes.push_back(common::Rect{52, 50, 4, 8}); // pad [71,59,77,69]
    bottom_eighth.dot_boxes.push_back(common::Rect{50, 54, 3, 3});  // pad [69,63,74,68]
    bottom_rest.rests.push_back(bottom_eighth);
    bottom_rest.abstain = measure::Abstain{"rest_row_failed"}; // D7：非目标行 abstain 要画行级框
    bottom.rests = bottom_rest;

    const std::vector<measure::StaffRowSymbols> rows{top, bottom};
    const std::vector<measure::StaffSymbols> targets{target};
    measure::MeasureResult result;
    measure::MeasureCell cell;
    cell.rests = target_rest;
    result.cells.push_back(cell);

    SECTION("多行：目标 rest 一次 + 非目标 rest/hook/dot 一次，crop 帧偏移") {
        const fs::path dir = root / "multi";
        auto written = aiaomr::cli::write_page_review(set, &skeleton, &result, &targets, &rows,
                                                      aiaomr::cli::ReviewStage::kMeasure, dir, 0);
        REQUIRE(written.ok());
        const auto parsed =
            common::parse_json_file(dir / "json" / "annotations.measure.review.json");
        REQUIRE(parsed.ok());
        const common::Json& items = parsed.value().at("items");
        CHECK(count_kind(items, "rest") == 2);
        CHECK(has_item(items, "rest", {41, 21, 53, 41})); // target（MeasureResult）
        CHECK(has_item(items, "rest", {59, 57, 69, 73})); // bottom：row rests 在 crop 帧
        CHECK(has_label(items, "rest", "r8"));            // 休止标签只写时值，不带 @L/full
        CHECK(has_label(items, "measure", "M1 p9 x8"));   // cell + 印刷号 + 多小节计数
        CHECK(count_kind(items, "rest_hook") == 1);
        CHECK(has_item(items, "rest_hook", {71, 59, 77, 69}));
        CHECK(count_kind(items, "glyph") == 1);
        CHECK(has_item(items, "glyph", {69, 63, 74, 68}));
        // 非目标行 abstain：行级框（bottom 行框 = crop(20,10) + {4,36,60,30}）+
        // 行标签，不重复整格框。
        CHECK(count_kind(items, "abstain") == 1);
        CHECK(has_item(items, "abstain", {24, 46, 84, 76}));
    }

    SECTION("无 staff_rows：保持只画目标 rests") {
        const fs::path dir = root / "single";
        auto written = aiaomr::cli::write_page_review(set, &skeleton, &result, &targets, nullptr,
                                                      aiaomr::cli::ReviewStage::kMeasure, dir, 0);
        REQUIRE(written.ok());
        const auto parsed =
            common::parse_json_file(dir / "json" / "annotations.measure.review.json");
        REQUIRE(parsed.ok());
        const common::Json& items = parsed.value().at("items");
        CHECK(count_kind(items, "rest") == 1);
        CHECK(has_item(items, "rest", {41, 21, 53, 41}));
        CHECK(count_kind(items, "rest_hook") == 0);
        CHECK(count_kind(items, "glyph") == 0);
    }
}

TEST_CASE("S30: 多行 --measure-index 单小节图按目标 staff 帧平移符号", "[cli][review][single]") {
    ScratchDir root("cli_review_single_measure_tmp");
    skeleton::SkeletonResult skeleton = two_row_skeleton();
    skeleton::MeasureCrop& crop = skeleton.measures.front();
    // 两行 local_box 非空 → count_staff_rows=2 → 走整格底图 + staff_frame_offset 平移。
    skeleton::MeasureCropImages images;
    images.image = white_image(120, 80);
    // 目标行 local_box 原点 = (4,4)；符号在 row-local 帧（head {10,20,8,6}、stem {8,18,2,14}）。
    const measure::StaffSymbols symbols = row_symbols(10, 20, 8, 18);
    const fs::path path = root / "measure_1.staff.review.png";
    const auto written = aiaomr::cli::write_single_measure_review(crop, images, symbols, path);
    REQUIRE(written.ok());
    const auto decoded = common::decode_image(path);
    REQUIRE(decoded.ok());
    const common::Image& image = decoded.value();
    const auto ink_count = [&image](const common::Rect& box) {
        int count = 0;
        for (int y = box.y; y < box.y1(); ++y) {
            for (int x = box.x; x < box.x1(); ++x) {
                if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
                    continue;
                }
                const std::uint8_t* pixel = image.pixel(x, y);
                for (int channel = 0; channel < image.channels; ++channel) {
                    if (pixel[channel] < 250) {
                        ++count;
                        break;
                    }
                }
            }
        }
        return count;
    };
    // 平移后 head 落在 {14,24,8,6}；未平移（回归前）才有的墨迹位置 {8,18} 起保持空白。
    CHECK(ink_count(common::Rect{14, 24, 8, 6}) > 0);
    CHECK(ink_count(common::Rect{8, 18, 4, 4}) == 0);
}
