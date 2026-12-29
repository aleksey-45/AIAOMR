// task-17：review 分阶段 overlay（purify band/core/rows、skeleton band/crop/rows）、
// V seam 按 seam_y 归行、符号 confidence 透传（低置信虚线框数据源）。
#include <filesystem>
#include <optional>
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

common::Json read_annotations(const fs::path& dir, const char* stage) {
    const auto parsed = common::parse_json_file(
        dir / "json" / (std::string("annotations.") + stage + ".review.json"));
    REQUIRE(parsed.ok());
    return parsed.value();
}

std::optional<double> confidence_of(const common::Json& items, const std::string& kind,
                                    double expected) {
    for (const auto& item : items) {
        if (item.at("kind") == kind && item.at("confidence").is_number() &&
            item.at("confidence").get<double>() == expected) {
            return expected;
        }
    }
    return std::nullopt;
}

purify::PurifiedSet one_page_set(int width, int height) {
    purify::PurifiedSet set;
    purify::PurifiedPage page;
    page.index = 0;
    page.image = white_image(width, height);
    set.pages.push_back(std::move(page));
    set.report.cls = purify::PurifyClass::kP;
    return set;
}

} // namespace

TEST_CASE("review overlays: purify 补 system/crop/rows，skeleton 补 system/crop/rows",
          "[cli][review][overlay]") {
    ScratchDir root("cli_review_overlay_tmp");
    purify::PurifiedSet set = one_page_set(80, 60);
    purify::ScoreSystem system;
    system.index = 1;
    system.band = common::Rect{0, 4, 80, 40};
    system.core = common::Rect{4, 8, 70, 20};
    purify::RowLine row;
    row.lines = {10.0f, 14.0f};
    system.rows.push_back(row);
    set.pages[0].systems.push_back(system);

    const fs::path purify_dir = root / "purify" / "unit";
    REQUIRE(aiaomr::cli::write_page_review(set, nullptr, nullptr, nullptr, nullptr,
                                           aiaomr::cli::ReviewStage::kPurify, purify_dir, 0)
                .ok());
    const common::Json purify_items = read_annotations(purify_dir, "purify").at("items");
    REQUIRE(purify_items.size() == 4);
    CHECK(purify_items[0].at("kind") == "system");
    CHECK(purify_items[0].at("bbox") == common::Json::array({0, 4, 80, 44}));
    CHECK(purify_items[0].at("color") == "#1E88E5");
    CHECK(purify_items[0].at("label") == "system 1");
    CHECK(purify_items[1].at("kind") == "crop");
    CHECK(purify_items[1].at("bbox") == common::Json::array({4, 8, 74, 28}));
    CHECK(purify_items[1].at("color") == "#F28C28");
    CHECK(purify_items[1].at("label") == "core 1");
    CHECK(purify_items[2].at("kind") == "staff_box");
    CHECK(purify_items[2].at("bbox") == common::Json::array({0, 10, 80, 11}));
    CHECK(purify_items[2].at("color") == "#9E9E9E");
    CHECK(purify_items[3].at("bbox") == common::Json::array({0, 14, 80, 15}));

    skeleton::SkeletonResult skeleton_result;
    skeleton::SystemLayout layout;
    layout.index = 1;
    layout.page = 0;
    layout.band = common::Rect{0, 4, 80, 40};
    skeleton::SystemRow system_row;
    system_row.lines = {10.0f, 14.0f};
    layout.rows.push_back(system_row);
    skeleton_result.meta.systems.push_back(layout);
    skeleton::MeasureCrop crop;
    crop.index = 1;
    crop.page = 0;
    crop.system = 1;
    crop.box = common::Rect{4, 8, 70, 20};
    skeleton_result.measures.push_back(crop);

    const fs::path skeleton_dir = root / "skeleton" / "unit";
    REQUIRE(aiaomr::cli::write_page_review(set, &skeleton_result, nullptr, nullptr, nullptr,
                                           aiaomr::cli::ReviewStage::kSkeleton, skeleton_dir, 0)
                .ok());
    const common::Json skeleton_items = read_annotations(skeleton_dir, "skeleton").at("items");
    REQUIRE(skeleton_items.size() == 5);
    CHECK(skeleton_items[0].at("kind") == "system");
    CHECK(skeleton_items[0].at("bbox") == common::Json::array({0, 4, 80, 44}));
    CHECK(skeleton_items[0].at("color") == "#00A6D6");
    CHECK(skeleton_items[1].at("kind") == "staff_box");
    CHECK(skeleton_items[1].at("bbox") == common::Json::array({0, 10, 80, 11}));
    CHECK(skeleton_items[2].at("bbox") == common::Json::array({0, 14, 80, 15}));
    CHECK(skeleton_items[3].at("kind") == "crop");
    CHECK(skeleton_items[3].at("bbox") == common::Json::array({4, 8, 74, 28}));
    CHECK(skeleton_items[3].at("color") == "#00FF66");
    CHECK(skeleton_items[4].at("kind") == "measure");
    CHECK(skeleton_items[4].at("label") == "M1");
}

TEST_CASE("V seam 按 seam_y 归行：行外取最近行并夹到行宽/行高，不再全塞首行",
          "[cli][review][relayout][seam]") {
    ScratchDir root("cli_review_seam_rows_tmp");
    purify::PurifiedSet set;
    set.report.cls = purify::PurifyClass::kV;
    purify::PurifiedPage page;
    page.index = 0;
    page.image = white_image(100, 90);
    page.seams = {2, 47, 80};
    for (int index = 0; index < 2; ++index) {
        purify::ScoreSystem system;
        system.index = index + 1;
        system.page = 0;
        system.band = common::Rect{10, 4 + index * 38, 80, 20};
        page.systems.push_back(system);
    }
    set.pages.push_back(std::move(page));

    skeleton::SkeletonResult skeleton_result;
    for (int index = 0; index < 2; ++index) {
        skeleton::SystemLayout layout;
        layout.index = index + 1;
        layout.page = 0;
        layout.band = common::Rect{10, 4 + index * 38, 80, 20};
        skeleton_result.meta.systems.push_back(layout);
        skeleton::MeasureCrop crop;
        crop.index = index + 1;
        crop.page = 0;
        crop.system = index + 1;
        crop.box = common::Rect{14, 6 + index * 38, 40, 24};
        skeleton_result.measures.push_back(crop);
    }
    const fs::path dir = root / "review" / "unit";
    REQUIRE(aiaomr::cli::write_page_review(set, &skeleton_result, nullptr, nullptr, nullptr,
                                           aiaomr::cli::ReviewStage::kSkeleton, dir, 0)
                .ok());
    const common::Json items = read_annotations(dir, "skeleton").at("items");
    std::vector<std::pair<int, int>> seams;
    for (const auto& item : items) {
        if (item.at("kind") == "seam") {
            seams.emplace_back(item.at("bbox")[1].get<int>(), item.at("bbox")[3].get<int>());
            CHECK(item.at("bbox")[0] == 0);
            CHECK(item.at("bbox")[2] == 80);
        }
    }
    // seam 2 → 行 1（y4..30）→ 目标 y0..1；47 → 行 2（y42..68）→ 目标 y31..32；
    // 80 在行 2 下方 → 夹到行底 y67..68 → 目标 y51..52。旧实现三条都会落在行 1。
    REQUIRE(seams.size() == 3);
    CHECK(seams[0] == std::pair<int, int>{0, 1});
    CHECK(seams[1] == std::pair<int, int>{31, 32});
    CHECK(seams[2] == std::pair<int, int>{51, 52});
}

TEST_CASE("review confidence 透传：head/accidental/dot/beam/flag/tab_digit/rest/signature",
          "[cli][review][confidence]") {
    ScratchDir root("cli_review_confidence_tmp");
    purify::PurifiedSet set = one_page_set(120, 80);
    skeleton::SkeletonResult skeleton_result;
    skeleton::SystemLayout layout;
    layout.index = 1;
    layout.page = 0;
    layout.band = common::Rect{0, 0, 120, 80};
    skeleton_result.meta.systems.push_back(layout);
    skeleton::SignatureGlyph glyph;
    glyph.page = 1;
    glyph.system = 1;
    glyph.kind = skeleton::SignatureKind::kClef;
    glyph.clef = skeleton::Clef::kBass;
    glyph.box = common::Rect{5, 5, 8, 10};
    glyph.confidence = 0.95;
    skeleton_result.meta.signature_glyphs.push_back(glyph);
    skeleton::MeasureCrop crop;
    crop.index = 1;
    crop.page = 0;
    crop.system = 1;
    crop.box = common::Rect{0, 0, 120, 80};
    skeleton_result.measures.push_back(crop);

    measure::StaffSymbols symbols;
    symbols.index = 1;
    measure::NoteHead head;
    head.box = common::Rect{10, 10, 8, 6};
    head.confidence = 0.91f;
    symbols.noteheads.push_back(head);
    measure::Accidental accidental;
    accidental.box = common::Rect{20, 10, 4, 6};
    accidental.confidence = 0.92f;
    symbols.accidentals.push_back(accidental);
    measure::DotMark dot;
    dot.box = common::Rect{30, 10, 3, 3};
    dot.confidence = 0.93f;
    symbols.dots.push_back(dot);
    measure::Stem stem;
    stem.box = common::Rect{40, 10, 2, 20};
    stem.confidence = 0.80f;
    symbols.stems.push_back(stem);
    measure::BeamMark beam;
    beam.quad = {common::PointF{50, 10}, common::PointF{70, 10}, common::PointF{70, 14},
                 common::PointF{50, 14}};
    beam.stems = {0};
    symbols.beams.push_back(beam);
    measure::FlagMark flag;
    flag.hook_index = 1;
    flag.stem_index = 0;
    flag.box = common::Rect{80, 10, 8, 8};
    flag.centerline = {common::PointF{82, 10}, common::PointF{86, 18}};
    symbols.flags.push_back(flag);
    const std::vector<measure::StaffSymbols> all_symbols{symbols};
    measure::MeasureResult result;
    measure::MeasureCell cell;
    measure::MeasureData data;
    data.index = 1;
    data.evidence.push_back({"tab_digit", common::Rect{60, 20, 8, 8}, 0.94, "A:3", {}});
    cell.measure = data;
    measure::RestData rests;
    rests.index = 1;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kEighth;
    rest.box = common::Rect{70, 20, 8, 12};
    rest.confidence = 0.96;
    rests.rests.push_back(rest);
    cell.rests = rests;
    result.cells.push_back(std::move(cell));

    const fs::path dir = root / "review" / "unit";
    REQUIRE(aiaomr::cli::write_page_review(set, &skeleton_result, &result, &all_symbols, nullptr,
                                           aiaomr::cli::ReviewStage::kMeasure, dir, 0)
                .ok());
    const common::Json items = read_annotations(dir, "measure").at("items");
    CHECK(confidence_of(items, "staff_ellipse", 0.91).has_value());
    CHECK(confidence_of(items, "glyph", 0.92).has_value());
    CHECK(confidence_of(items, "glyph", 0.93).has_value());
    CHECK(confidence_of(items, "beam", 0.80).has_value());
    CHECK(confidence_of(items, "flag", 0.80).has_value());
    CHECK(confidence_of(items, "tab_digit", 0.94).has_value());
    CHECK(confidence_of(items, "rest", 0.96).has_value());
    CHECK(confidence_of(items, "signature_clef", 0.95).has_value());
}
