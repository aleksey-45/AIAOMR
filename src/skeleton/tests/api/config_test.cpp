// skeleton 参数接线：嵌套子段优先、旧扁平 [skeleton] 键 fallback、坏类型/未知键语义。
#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;

namespace {

common::Json empty_config() {
    return common::Json::object();
}

// [skeleton] 段；子段按需由调用方挂载。
common::Json skeleton_config() {
    common::Json config = empty_config();
    config["skeleton"] = common::Json::object();
    return config;
}

}  // namespace

TEST_CASE("skeleton config: 无 [skeleton] 段 → 全默认值", "[skeleton][config]") {
    const auto options = skeleton::load_options(empty_config());
    REQUIRE(options.ok());
    CHECK(options.value() == skeleton::SkeletonOptions{});
    CHECK(options.value().keep_crop_sub_images);  // 运行期选项默认 true
}

TEST_CASE("skeleton config: 嵌套子段覆盖生效", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["lines"]["staff_lines"] = 4;
    root["lines"]["line_spacing_tol"] = 0.1;
    root["split"]["staff_bar_coverage"] = 0.80;
    root["crop"]["crop_margin_deg"] = 0.75;
    root["header"]["header_window_deg"] = 9.0;
    root["marks"]["mark_text_digit_accept"] = 0.6;
    root["printed"]["printed_max_digits"] = 3;
    root["count"]["count_digit_accept"] = 0.4;
    root["video"]["video_printed_digit_accept"] = 0.5;
    root["video"]["video_count_cut_ratio"] = 0.6;
    root["video"]["video_printed_relaxed_number_cut"] = true;
    root["video"]["video_printed_split_merged_digits"] = true;
    root["video"]["video_printed_local_cut_offset"] = 20.0;
    root["video"]["video_printed_merged_max_digits"] = 3;
    root["video"]["video_printed_merged_window_max_ratio"] = 0.8;
    root["common"]["repeat_dot_min_area_deg2"] = 0.02;
    root["max_pages"] = 3;
    root["video_scale"] = true;

    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    const auto& t = options.value().thresholds;
    CHECK(options.value().max_pages == 3);
    CHECK(options.value().max_measures == 4096);
    CHECK(options.value().video_scale);
    CHECK(t.lines.staff_lines == 4);
    CHECK(t.lines.line_spacing_tol == 0.1);
    CHECK(t.split.staff_bar_coverage == 0.80);
    CHECK(t.crop.crop_margin_deg == 0.75);
    CHECK(t.header.window_deg == 9.0);
    CHECK(t.marks.text_digit_accept == 0.6);
    CHECK(t.printed.max_digits == 3);
    CHECK(t.count.digit_accept == 0.4);
    CHECK(t.printed.video_digit_accept == 0.5);
    CHECK(t.count.video_cut_ratio == 0.6);
    // 浅灰/粘连号补救（默认关，配置显式打开）。
    CHECK(t.printed.video_relaxed_number_cut);
    CHECK(t.printed.video_split_merged_digits);
    CHECK(t.printed.video_local_cut_offset == 20.0);
    CHECK(t.printed.video_merged_digit_max_digits == 3);
    CHECK(t.printed.video_merged_digit_window_max_ratio == 0.8);
    CHECK(t.common.repeat_dot_min_area_deg2 == Catch::Approx(0.02));
    // 未覆盖的键保持默认。
    CHECK(t.crop.max_crop_px == 6144);
}

TEST_CASE("skeleton config: 旧扁平 [skeleton] 键作 fallback", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["staff_lines"] = 4;
    root["crop_margin_deg"] = 0.75;
    root["header_window_deg"] = 9.0;
    root["printed_max_digits"] = 3;
    root["video_count_cut_ratio"] = 0.6;

    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    const auto& t = options.value().thresholds;
    CHECK(t.lines.staff_lines == 4);
    CHECK(t.crop.crop_margin_deg == 0.75);
    CHECK(t.header.window_deg == 9.0);
    CHECK(t.printed.max_digits == 3);
    CHECK(t.count.video_cut_ratio == 0.6);
}

TEST_CASE("skeleton config: 嵌套子段优先于旧扁平键", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["staff_lines"] = 4;          // 旧扁平键
    root["lines"]["staff_lines"] = 6;  // 新嵌套键应胜出
    root["header_window_deg"] = 9.0;   // 只有旧键 → 仍生效
    root["header"]["header_window_deg"] = 11.0;

    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.lines.staff_lines == 6);
    CHECK(options.value().thresholds.header.window_deg == 11.0);
}

TEST_CASE("skeleton config: 坏类型回退默认值", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["lines"]["staff_lines"] = "four";
    root["crop"]["crop_margin_deg"] = "wide";
    root["header"]["header_window_deg"] = false;
    root["printed"]["printed_max_digits"] = "4";
    root["max_pages"] = "many";

    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    const auto& t = options.value().thresholds;
    CHECK(options.value().max_pages == 64);
    CHECK(t.lines.staff_lines == 5);
    CHECK(t.crop.crop_margin_deg == 0.5);
    CHECK(t.header.window_deg == 10.5);
    CHECK(t.printed.max_digits == 4);
}

TEST_CASE("skeleton config: 未知键忽略且运行期选项不读配置", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["made_up_threshold"] = 42;
    root["lines"]["made_up_lines_threshold"] = 1;
    root["crop"]["crop_margin_deg"] = 0.6;
    // 运行期选项（不对应 TOML 键）：写进配置也不生效。
    root["keep_crop_sub_images"] = false;

    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.crop.crop_margin_deg == 0.6);
    CHECK(options.value().thresholds.crop.max_crop_px == 6144);
    CHECK(options.value().keep_crop_sub_images);
}

TEST_CASE("skeleton config: [skeleton] 不是 object → 全默认值", "[skeleton][config]") {
    common::Json config = empty_config();
    config["skeleton"] = 42;
    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value() == skeleton::SkeletonOptions{});
}


