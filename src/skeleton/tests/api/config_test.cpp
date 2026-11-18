// S9：skeleton 参数接线（configs/skeleton.toml → SkeletonOptions/SkeletonThresholds）。
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../synthetic_page.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;

TEST_CASE("skeleton config: 无 [skeleton] 段 → 全默认值", "[skeleton][config]") {
    const common::Json empty = common::Json::object();
    const auto options = skeleton::load_options(empty);
    REQUIRE(options.ok());
    CHECK(options.value().max_pages == 64);
    CHECK(options.value().max_measures == 4096);
    CHECK_FALSE(options.value().video_scale);
    CHECK(options.value().thresholds == skeleton::SkeletonThresholds{});
}

TEST_CASE("skeleton config: 缺键回退默认值", "[skeleton][config]") {
    const common::Json config = {{"skeleton", {{"crop_margin_deg", 1.25}}}};
    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.crop.crop_margin_deg == 1.25);
    // 未给的键保持默认。
    CHECK(options.value().thresholds.crop.max_crop_px == 4096);
    CHECK(options.value().thresholds == [&] {
        skeleton::SkeletonThresholds expected;
        expected.crop.crop_margin_deg = 1.25;
        return expected;
    }());
}

TEST_CASE("skeleton config: 覆盖各模块代表键生效", "[skeleton][config]") {
    const common::Json config = {
        {"skeleton",
         {
             {"max_pages", 3},
             {"max_measures", 10},
             {"video_scale", true},
             {"staff_lines", 4},
             {"line_spacing_tol", 0.1},
             {"tab_spacing_ratio", 1.5},
             {"tab_gap_min_deg", 1.0},
             {"tab_gap_max_deg", 12.5},
             {"staff_bar_coverage", 0.80},
             {"tab_bar_coverage", 0.70},
             {"crop_margin_deg", 0.75},
             {"boundary_trim_search_deg", 1.2},
             {"max_crop_px", 2048},
             {"header_region_ratio", 0.3},
             {"header_window_deg", 9.0},
             {"mark_bar_coverage", 0.80},
             {"mark_text_digit_accept", 0.6},
             {"printed_digit_accept", 0.7},
             {"printed_max_digits", 3},
             {"video_printed_digit_accept", 0.5},
             {"count_digit_accept", 0.4},
             {"count_bar_min_coverage", 0.45},
             {"video_count_cut_ratio", 0.6},
         }}};
    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    const auto& t = options.value().thresholds;
    CHECK(options.value().max_pages == 3);
    CHECK(options.value().max_measures == 10);
    CHECK(options.value().video_scale);
    CHECK(t.lines.staff_lines == 4);
    CHECK(t.lines.line_spacing_tol == 0.1);
    CHECK(t.lines.tab_spacing_ratio == 1.5);
    CHECK(t.lines.tab_gap_min_deg == 1.0);
    CHECK(t.lines.tab_gap_max_deg == 12.5);
    CHECK(t.split.staff_bar_coverage == 0.80);
    CHECK(t.split.tab_bar_coverage == 0.70);
    CHECK(t.crop.crop_margin_deg == 0.75);
    CHECK(t.crop.boundary_trim_search_deg == 1.2);
    CHECK(t.crop.max_crop_px == 2048);
    CHECK(t.header.region_ratio == 0.3);
    CHECK(t.header.window_deg == 9.0);
    CHECK(t.marks.bar_coverage == 0.80);
    CHECK(t.marks.text_digit_accept == 0.6);
    CHECK(t.printed.digit_accept == 0.7);
    CHECK(t.printed.max_digits == 3);
    CHECK(t.printed.video_digit_accept == 0.5);
    CHECK(t.count.digit_accept == 0.4);
    CHECK(t.count.bar_min_coverage == 0.45);
    CHECK(t.count.video_cut_ratio == 0.6);
}

TEST_CASE("skeleton config: 坏类型回退默认值不崩溃", "[skeleton][config]") {
    const common::Json config = {
        {"skeleton",
         {
             {"max_pages", "not-an-int"},
             {"crop_margin_deg", "not-a-number"},
             {"staff_lines", true},
             {"header_window_deg", false},
             {"printed_max_digits", "4"},
             {"count_bar_min_coverage", "half"},
         }}};
    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().max_pages == 64);
    CHECK(options.value().thresholds.crop.crop_margin_deg == 0.5);
    CHECK(options.value().thresholds.lines.staff_lines == 5);
    CHECK(options.value().thresholds.header.window_deg == 10.5);
    CHECK(options.value().thresholds.printed.max_digits == 4);
    CHECK(options.value().thresholds.count.bar_min_coverage == 0.50);
}

TEST_CASE("skeleton config: 未知键忽略（与 purify 一致）", "[skeleton][config]") {
    const common::Json config = {
        {"skeleton", {{"made_up_threshold", 42}, {"crop_margin_deg", 0.6}}}};
    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.crop.crop_margin_deg == 0.6);
    CHECK(options.value().thresholds.crop.max_crop_px == 4096);
}

TEST_CASE("skeleton config: crop_margin_deg 真的改变裁片", "[skeleton][config]") {
    const auto set = aiaomr::skeleton::test::make_two_system_page();
    const auto default_result = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    REQUIRE(default_result.ok());

    skeleton::SkeletonOptions enlarged;
    enlarged.thresholds.crop.crop_margin_deg = 2.0;
    const auto enlarged_result = skeleton::build_skeleton(set, enlarged);
    REQUIRE(enlarged_result.ok());
    REQUIRE_FALSE(default_result.value().measures.empty());
    REQUIRE_FALSE(enlarged_result.value().measures.empty());
    // crop_margin_deg 只做纵向（上下）外扩；横向由边界装饰裁切决定，不随 margin 变化。
    CHECK(enlarged_result.value().measures.front().box.height >
          default_result.value().measures.front().box.height);
    CHECK(enlarged_result.value().measures.front().box.width ==
          default_result.value().measures.front().box.width);
}

TEST_CASE("skeleton config: max_crop_px 触发 crop_scaled warning", "[skeleton][config]") {
    const auto set = aiaomr::skeleton::test::make_two_system_page();
    skeleton::SkeletonOptions tiny;
    tiny.thresholds.crop.max_crop_px = 8;
    const auto result = skeleton::build_skeleton(set, tiny);
    REQUIRE(result.ok());
    bool found = false;
    for (const auto& warning : result.value().warnings) {
        if (warning.code == "crop_scaled") {
            found = true;
            break;
        }
    }
    CHECK(found);
}
