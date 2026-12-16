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
    CHECK(options.value().keep_crop_sub_images);
}

TEST_CASE("skeleton config: 嵌套子段覆盖生效", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["lines"]["line_spacing_tol"] = 0.1;
    root["split"]["staff_bar_coverage"] = 0.80;
    root["crop"]["crop_margin_deg"] = 0.75;
    root["common"]["repeat_dot_min_area_deg2"] = 0.02;
    root["max_pages"] = 3;

    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    const auto& t = options.value().thresholds;
    CHECK(options.value().max_pages == 3);
    CHECK(options.value().max_measures == 4096);
    CHECK(t.lines.line_spacing_tol == 0.1);
    CHECK(t.split.staff_bar_coverage == 0.80);
    CHECK(t.crop.crop_margin_deg == 0.75);
    CHECK(t.common.repeat_dot_min_area_deg2 == Catch::Approx(0.02));
}

TEST_CASE("skeleton config: 22 个阈值键逐键覆盖到对应字段", "[skeleton][config]") {
    // spec §4 默认值表 + checker 静态映射锁默认值；这里锁每个可配键覆盖的是目标字段。
    const common::Json config = common::Json::parse(R"({
        "skeleton": {
            "common": {
                "repeat_dot_max_deg": 0.9,
                "repeat_dot_min_area_deg2": 0.02,
                "repeat_dot_reach_deg": 1.3,
                "repeat_dot_row_tol_deg": 0.5,
                "merge_gap_deg": 0.7,
                "merge_dy_deg": 0.2,
                "merge_dh_ratio": 0.12
            },
            "lines": {
                "line_spacing_tol": 0.3,
                "tab_spacing_ratio": 1.3,
                "tab_gap_min_deg": 2.2,
                "tab_gap_max_deg": 22.0
            },
            "split": {
                "staff_bar_coverage": 0.91,
                "tab_bar_coverage": 0.76,
                "bar_cluster_gap_deg": 1.6,
                "min_measure_width_deg": 0.16,
                "interior_margin_deg": 0.26,
                "tab_band_trusted_deg": 2.6,
                "edge_gap_deg": 5.1,
                "edge_take_deg": 3.6,
                "edge_clear_deg": 2.1
            },
            "crop": {
                "crop_margin_deg": 0.6,
                "boundary_trim_search_deg": 1.7
            }
        }
    })");
    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    skeleton::SkeletonOptions expected;
    expected.thresholds.common.repeat_dot_max_deg = 0.9;
    expected.thresholds.common.repeat_dot_min_area_deg2 = 0.02;
    expected.thresholds.common.repeat_dot_reach_deg = 1.3;
    expected.thresholds.common.repeat_dot_row_tol_deg = 0.5;
    expected.thresholds.common.merge_gap_deg = 0.7;
    expected.thresholds.common.merge_dy_deg = 0.2;
    expected.thresholds.common.merge_dh_ratio = 0.12;
    expected.thresholds.lines.line_spacing_tol = 0.3;
    expected.thresholds.lines.tab_spacing_ratio = 1.3;
    expected.thresholds.lines.tab_gap_min_deg = 2.2;
    expected.thresholds.lines.tab_gap_max_deg = 22.0;
    expected.thresholds.split.staff_bar_coverage = 0.91;
    expected.thresholds.split.tab_bar_coverage = 0.76;
    expected.thresholds.split.bar_cluster_gap_deg = 1.6;
    expected.thresholds.split.min_measure_width_deg = 0.16;
    expected.thresholds.split.interior_margin_deg = 0.26;
    expected.thresholds.split.tab_band_trusted_deg = 2.6;
    expected.thresholds.split.edge_gap_deg = 5.1;
    expected.thresholds.split.edge_take_deg = 3.6;
    expected.thresholds.split.edge_clear_deg = 2.1;
    expected.thresholds.crop.crop_margin_deg = 0.6;
    expected.thresholds.crop.boundary_trim_search_deg = 1.7;
    CHECK(options.value().thresholds == expected.thresholds);
}

TEST_CASE("skeleton config: 旧扁平 [skeleton] 键作 fallback", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["line_spacing_tol"] = 0.1;
    root["crop_margin_deg"] = 0.75;

    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    const auto& t = options.value().thresholds;
    CHECK(t.lines.line_spacing_tol == 0.1);
    CHECK(t.crop.crop_margin_deg == 0.75);
}

TEST_CASE("skeleton config: 嵌套子段优先于旧扁平键", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["line_spacing_tol"] = 0.1;
    root["lines"]["line_spacing_tol"] = 0.3;

    const auto options = skeleton::load_options(config);
    REQUIRE(options.ok());
    CHECK(options.value().thresholds.lines.line_spacing_tol == 0.3);
}

TEST_CASE("skeleton config: 坏类型返回 E_CONFIG_ERROR", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["lines"]["line_spacing_tol"] = "loose";
    root["crop"]["crop_margin_deg"] = "wide";
    root["max_pages"] = "many";

    const auto options = skeleton::load_options(config);
    REQUIRE_FALSE(options.ok());
    CHECK(options.error().code == common::ErrorCode::kConfigError);
    CHECK(options.error().message.find("expected ") != std::string::npos);
}

TEST_CASE("skeleton config: 每个坏类型键都点名完整路径", "[skeleton][config]") {
    SECTION("嵌套键") {
        common::Json config = skeleton_config();
        config["skeleton"]["lines"]["line_spacing_tol"] = "loose";
        const auto options = skeleton::load_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("skeleton.lines.line_spacing_tol") != std::string::npos);
        CHECK(options.error().message.find("expected number") != std::string::npos);
    }
    SECTION("顶层 option") {
        common::Json config = skeleton_config();
        config["skeleton"]["max_pages"] = "many";
        const auto options = skeleton::load_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("skeleton.max_pages") != std::string::npos);
        CHECK(options.error().message.find("expected integer") != std::string::npos);
    }
    SECTION("旧扁平阈值键") {
        common::Json config = skeleton_config();
        config["skeleton"]["line_spacing_tol"] = "loose";
        const auto options = skeleton::load_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("skeleton.line_spacing_tol") != std::string::npos);
    }
}

TEST_CASE("skeleton config: 未知键返回 E_CONFIG_ERROR", "[skeleton][config]") {
    common::Json config = skeleton_config();
    common::Json& root = config["skeleton"];
    root["made_up_threshold"] = 42;

    const auto options = skeleton::load_options(config);
    REQUIRE_FALSE(options.ok());
    CHECK(options.error().code == common::ErrorCode::kConfigError);
    CHECK(options.error().message.find("unknown config key: skeleton.made_up_threshold") !=
          std::string::npos);
}

TEST_CASE("skeleton config: 嵌套未知键/运行期选项名不是 TOML 键", "[skeleton][config]") {
    SECTION("嵌套未知键") {
        common::Json config = skeleton_config();
        config["skeleton"]["lines"]["made_up_lines_threshold"] = 1;
        const auto options = skeleton::load_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("skeleton.lines.made_up_lines_threshold") !=
              std::string::npos);
    }
    SECTION("运行期选项不进 TOML") {
        common::Json config = skeleton_config();
        config["skeleton"]["keep_crop_sub_images"] = false;
        const auto options = skeleton::load_options(config);
        REQUIRE_FALSE(options.ok());
        CHECK(options.error().code == common::ErrorCode::kConfigError);
        CHECK(options.error().message.find("skeleton.keep_crop_sub_images") != std::string::npos);
    }
}

TEST_CASE("skeleton config: [skeleton] 不是 object → E_CONFIG_ERROR", "[skeleton][config]") {
    common::Json config = empty_config();
    config["skeleton"] = 42;
    const auto options = skeleton::load_options(config);
    REQUIRE_FALSE(options.ok());
    CHECK(options.error().code == common::ErrorCode::kConfigError);
    CHECK(options.error().message.find("config skeleton") != std::string::npos);
}
