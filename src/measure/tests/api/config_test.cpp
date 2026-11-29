// M3-TAB：measure 参数接线（configs/measure.toml -> ReadOptions/MeasureThresholds）。
#include <set>
#include <string>

#include "catch_amalgamated.hpp"

#include "../test_helpers.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace test = aiaomr::measure::test;

TEST_CASE("measure config: 无 [measure] 段 -> 全默认值", "[measure][config]") {
    const auto options = measure::load_options(common::Json::object());
    REQUIRE(options.ok());
    CHECK_FALSE(options.value().enable_ai_review);
    CHECK(options.value().thresholds == measure::MeasureThresholds{});
}

TEST_CASE("measure config: 默认值（TAB-only：tab_digits/slides/glyphs/columns）",
          "[measure][config]") {
    const measure::MeasureThresholds thresholds;
    // tab_digits（长度单位 = TAB 弦距）
    CHECK(thresholds.tab_digits.band_pad_deg == 0.5);
    CHECK(thresholds.tab_digits.block_width_min_deg == 0.25);
    CHECK(thresholds.tab_digits.block_width_max_deg == 0.80);
    CHECK(thresholds.tab_digits.block_height_min_deg == 0.68);
    CHECK(thresholds.tab_digits.block_height_max_deg == 1.00);
    CHECK(thresholds.tab_digits.block_min_area_deg2 == 0.03);
    CHECK(thresholds.tab_digits.glyph_gap_deg == 0.35);
    CHECK(thresholds.tab_digits.max_glyphs == 2);
    CHECK(thresholds.tab_digits.string_center_max_deg == 0.5);
    CHECK(thresholds.tab_digits.slide_height_ratio == 0.82);
    CHECK(thresholds.tab_digits.slide_width_ratio == 0.90);
    // tab_slides（滑音斜线：长度/间隙单位 = TAB 弦距，角度 = 度）
    CHECK(thresholds.tab_slides.min_angle_deg == 20.0);
    CHECK(thresholds.tab_slides.max_angle_deg == 75.0);
    CHECK(thresholds.tab_slides.min_length_deg == 0.5);
    CHECK(thresholds.tab_slides.max_link_gap_deg == 1.2);
    CHECK(thresholds.tab_slides.max_center_dy_deg == 1.5);
    CHECK(thresholds.tab_slides.self_overlap == 0.5);
    CHECK(thresholds.tab_slides.hough_gap_deg == 0.2);
    // glyphs（16x24 归一化画布 + 双闸）
    CHECK(thresholds.glyphs.template_width == 16);
    CHECK(thresholds.glyphs.template_height == 24);
    CHECK(thresholds.glyphs.accept_min == 0.75);
    CHECK(thresholds.glyphs.margin_min == 0.02);
    // columns（同列间隙）
    CHECK(thresholds.columns.chord_gap_deg == 0.5);
}

TEST_CASE("measure config: 缺键回退默认值", "[measure][config]") {
    const common::Json config = {{"measure", {{"column_chord_gap_deg", 0.8}}}};
    const auto options = measure::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.columns.chord_gap_deg == 0.8);
    CHECK(options.value().thresholds.tab_digits.band_pad_deg == 0.5);
    CHECK(options.value().thresholds == [&] {
        measure::MeasureThresholds expected;
        expected.columns.chord_gap_deg = 0.8;
        return expected;
    }());
}

TEST_CASE("measure config: 覆盖各分组代表键生效", "[measure][config]") {
    const common::Json config = {
        {"measure",
         {
             {"enable_ai_review", true},
             {"tab_band_pad_deg", 0.75},
             {"tab_block_width_min_deg", 0.2},
             {"tab_block_width_max_deg", 0.9},
             {"tab_block_height_min_deg", 0.5},
             {"tab_block_height_max_deg", 1.1},
             {"tab_block_min_area_deg2", 0.04},
             {"tab_glyph_gap_deg", 0.4},
             {"tab_max_glyphs", 1},
             {"tab_string_center_max_deg", 0.45},
             {"tab_slide_height_ratio", 0.8},
             {"tab_slide_width_ratio", 0.85},
             {"tab_slide_min_angle_deg", 25.0},
             {"tab_slide_max_angle_deg", 70.0},
             {"tab_slide_min_length_deg", 0.6},
             {"tab_slide_max_link_gap_deg", 1.1},
             {"tab_slide_max_center_dy_deg", 1.3},
             {"tab_slide_self_overlap", 0.4},
             {"tab_slide_hough_gap_deg", 0.3},
             {"glyph_template_width", 12},
             {"glyph_template_height", 20},
             {"glyph_accept_min", 0.7},
             {"glyph_margin_min", 0.1},
             {"column_chord_gap_deg", 0.6},
             {"video_block_width_min_deg", 0.3},
             {"video_block_height_min_deg", 0.7},
             {"video_paren_min_height_deg", 1.1},
             {"video_paren_max_width_deg", 0.32},
             {"video_paren_max_height_deg", 1.5},
         }}};
    const auto options = measure::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().enable_ai_review);
    const auto& t = options.value().thresholds;
    CHECK(t.tab_digits.band_pad_deg == 0.75);
    CHECK(t.tab_digits.block_width_min_deg == 0.2);
    CHECK(t.tab_digits.block_width_max_deg == 0.9);
    CHECK(t.tab_digits.block_height_min_deg == 0.5);
    CHECK(t.tab_digits.block_height_max_deg == 1.1);
    CHECK(t.tab_digits.block_min_area_deg2 == 0.04);
    CHECK(t.tab_digits.glyph_gap_deg == 0.4);
    CHECK(t.tab_digits.max_glyphs == 1);
    CHECK(t.tab_digits.string_center_max_deg == 0.45);
    CHECK(t.tab_digits.slide_height_ratio == 0.8);
    CHECK(t.tab_digits.slide_width_ratio == 0.85);
    CHECK(t.tab_slides.min_angle_deg == 25.0);
    CHECK(t.tab_slides.max_angle_deg == 70.0);
    CHECK(t.tab_slides.min_length_deg == 0.6);
    CHECK(t.tab_slides.max_link_gap_deg == 1.1);
    CHECK(t.tab_slides.max_center_dy_deg == 1.3);
    CHECK(t.tab_slides.self_overlap == 0.4);
    CHECK(t.tab_slides.hough_gap_deg == 0.3);
    CHECK(t.glyphs.template_width == 12);
    CHECK(t.glyphs.template_height == 20);
    CHECK(t.glyphs.accept_min == 0.7);
    CHECK(t.glyphs.margin_min == 0.1);
    CHECK(t.columns.chord_gap_deg == 0.6);
    CHECK(t.video_scale.block_width_min_deg == 0.3);
    CHECK(t.video_scale.block_height_min_deg == 0.7);
    CHECK(t.video_scale.paren_min_height_deg == 1.1);
    CHECK(t.video_scale.paren_max_width_deg == 0.32);
    CHECK(t.video_scale.paren_max_height_deg == 1.5);
}

TEST_CASE("measure config: 坏类型回退默认值不崩溃", "[measure][config]") {
    const common::Json config = {
        {"measure",
         {
             {"enable_ai_review", "yes"},
             {"tab_band_pad_deg", "wide"},
             {"tab_max_glyphs", true},
             {"glyph_accept_min", "high"},
             {"column_chord_gap_deg", false},
         }}};
    const auto options = measure::load_options(config);
    REQUIRE(options.ok());
    CHECK_FALSE(options.value().enable_ai_review);
    CHECK(options.value().thresholds.tab_digits.band_pad_deg == 0.5);
    CHECK(options.value().thresholds.tab_digits.max_glyphs == 2);
    CHECK(options.value().thresholds.glyphs.accept_min == 0.75);
    CHECK(options.value().thresholds.columns.chord_gap_deg == 0.5);
    CHECK(options.value().thresholds == measure::MeasureThresholds{});
}

TEST_CASE("measure config: 未知键忽略（与 skeleton/purify 一致）", "[measure][config]") {
    const common::Json config = {
        {"measure", {{"made_up_threshold", 42}, {"column_chord_gap_deg", 0.7}}}};
    const auto options = measure::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.columns.chord_gap_deg == 0.7);
    CHECK(options.value().thresholds.tab_digits.block_min_area_deg2 == 0.03);
}

TEST_CASE("measure config: configs/measure.toml 接线完整且等于默认值", "[measure][config]") {
    const auto loaded = common::load_config(test::repo_root() / "configs" / "measure.toml");
    REQUIRE(loaded.ok());
    REQUIRE(loaded.value().contains("measure"));
    const common::Json& table = loaded.value()["measure"];

    // 文件里的每个键都必须被 load_options / load_rest_options 消费（防止拼写错误/孤儿键）。
    const std::set<std::string> expected = {
        "enable_ai_review",
        "rests",
        "tab_band_pad_deg",
        "tab_block_width_min_deg",
        "tab_block_width_max_deg",
        "tab_block_height_min_deg",
        "tab_block_height_max_deg",
        "tab_block_min_area_deg2",
        "tab_glyph_gap_deg",
        "tab_max_glyphs",
        "tab_string_center_max_deg",
        "tab_slide_height_ratio",
        "tab_slide_width_ratio",
        "tab_slide_min_angle_deg",
        "tab_slide_max_angle_deg",
        "tab_slide_min_length_deg",
        "tab_slide_max_link_gap_deg",
        "tab_slide_max_center_dy_deg",
        "tab_slide_self_overlap",
        "tab_slide_hough_gap_deg",
        "glyph_template_width",
        "glyph_template_height",
        "glyph_accept_min",
        "glyph_margin_min",
        "video_block_width_min_deg",
        "video_block_height_min_deg",
        "video_paren_min_height_deg",
        "video_paren_max_width_deg",
        "video_paren_max_height_deg",
        "column_chord_gap_deg",
    };
    std::set<std::string> actual;
    for (const auto& [key, value] : table.items()) {
        (void)value;
        actual.insert(key);
    }
    CHECK(actual == expected);

    // 默认配置文件必须与层内默认值一致（改动默认值时要同步配置）。
    const auto options = measure::load_options(loaded.value());
    REQUIRE(options.ok());
    CHECK(options.value().thresholds == measure::MeasureThresholds{});
    CHECK_FALSE(options.value().enable_ai_review);

    const auto rest_options = measure::load_rest_options(loaded.value());
    REQUIRE(rest_options.ok());
    CHECK(rest_options.value().thresholds == measure::RestThresholds{});
}
