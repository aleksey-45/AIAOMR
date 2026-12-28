#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "image.hpp"
#include "../support.hpp"

// C3 发现 kletka/night_dancer/old_man 的 ±2° 旋转在 purify 因
// p_staff_spacing_unmeasurable 失败：P 先做行 run 几何测量、后 deskew，倾斜把 5 线组的
// 水平 run 打断。这里用 assessment 原图（parade）派生 ±2° 图到 build/tmp，锁定：
//   - 几何失败且 enable_deskew 时先去斜救回，再按 20–30deg 归一化并产出系统行；
//   - 正常可测页不进入救回，原顺序/输出不变（固定基线尺寸/线距，去斜开关逐字节一致）；
//   - 关闭去斜或页面不可测时仍返回 p_staff_spacing_unmeasurable。
// 派生图只写 build/tmp；原图不改、不入库（不合成页面样本，仅做整页旋转派生）。

namespace {

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
using aiaomr::purify::test_support::repo_root;
using aiaomr::purify::test_support::rotate_image;
using aiaomr::test_support::fill_rect;

constexpr int kParadeWidth = 1328;
constexpr int kParadeHeight = 428;
// 正常 parade 页的既有基线（CLI class=P 同参数；见 purify baseline report）。
constexpr int kBaselineStaffSpacing = 11;
constexpr int kBaselinePageWidth = 2068;
constexpr int kBaselinePageHeight = 731;

std::filesystem::path derived_dir() {
    return repo_root() / "build" / "tmp" / "purify_rotation";
}

recognition::ImageProfile profile_of(recognition::InputClass cls) {
    recognition::ImageProfile profile;
    profile.cls = cls;
    profile.provider = "test";
    return profile;
}

// 与 CLI class=P 的净化参数一致：类画像（resolve_for_class）从默认配置补 P 默认。
purify::PurifyOptions p_options() {
    auto loaded = purify::load_options(aiaomr::common::Json::object());
    REQUIRE(loaded.ok());
    return purify::resolve_for_class(loaded.take(), recognition::InputClass::kP);
}

// 从 assessment 原图派生 ±2° 图写到 build/tmp 并读回（验证生成物可被 CLI/API 解码）。
common::Image derive_rotated_page(const common::Image& original, double angle_deg,
                                  const std::string& file_name) {
    const common::Image rotated = rotate_image(original, angle_deg);
    const std::filesystem::path path = derived_dir() / file_name;
    if (!common::encode_png(rotated, path).ok()) {
        return {};
    }
    auto decoded = common::decode_image(path);
    return decoded.ok() ? decoded.take() : common::Image{};
}

common::Image make_unmeasurable_page(int width, int height, bool with_single_line) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    if (with_single_line) {
        // 只有一条粗横线、凑不出 5 线等距组；用于确认救回路径仍保留明确错误。
        fill_rect(image, common::Rect{0, 50, width, 2}, 30);
    }
    return image;
}

} // namespace

TEST_CASE("purify API: ±2° 旋转页先去斜救回几何，再归一化并可产出系统行",
          "[purify][api][rotation]") {
    const auto original = common::decode_image(repo_root() / "assessment" / "P" / "piano" /
                                               "parade" / "images" / "page_001.png");
    REQUIRE(original.ok());
    REQUIRE(original.value().width == kParadeWidth);
    REQUIRE(original.value().height == kParadeHeight);
    const recognition::ImageProfile profile = profile_of(recognition::InputClass::kP);
    const purify::PurifyOptions options = p_options();

    struct Case {
        double angle;
        const char* file_name;
    };
    for (const Case& item :
         {Case{2.0, "parade_rotate_p2deg.png"}, Case{-2.0, "parade_rotate_m2deg.png"}}) {
        INFO("derived angle " << item.angle);
        const common::Image derived =
            derive_rotated_page(original.value(), item.angle, item.file_name);
        REQUIRE_FALSE(derived.empty());
        REQUIRE(derived.width == kParadeWidth);
        REQUIRE(derived.height == kParadeHeight);

        const auto result = purify::purify(derived, profile, options);
        REQUIRE(result.ok());
        const purify::PurifiedSet& set = result.value();
        REQUIRE(set.pages.size() == 1);
        REQUIRE(set.report.input_scale_events.size() == 1);
        const purify::PurifyScaleEvent& event = set.report.input_scale_events.front();
        // 救回后 5 线组可测（11/12px 量级）→ 按 P 规则放大到 20deg。
        CHECK(event.estimated_deg >= 9);
        CHECK(event.estimated_deg <= 15);
        CHECK(event.target_deg == 20);
        CHECK(event.code == "input_upscaled");
        CHECK(event.scale == Catch::Approx(20.0 / event.estimated_deg).epsilon(0.01));
        CHECK(std::any_of(set.report.warnings.begin(), set.report.warnings.end(),
                          [](const purify::PurifyWarning& warning) {
                              return warning.code == "p_scale_normalized";
                          }));

        const purify::PurifiedPage& page = set.pages.front();
        // T4：默认不保留页图，用尺寸快照与按需投影检查。
        CHECK(page.image.empty());
        CHECK(page.image_width > kParadeWidth);
        CHECK(page.image_height > kParadeHeight);
        const std::vector<int> indices{0};
        const auto projected = purify::compose_pages(set, indices, true);
        REQUIRE(projected.ok());
        CHECK(projected.value().front().image.channels == 3);
        CHECK(projected.value().front().image.width == page.image_width);
        CHECK(projected.value().front().image.height == page.image_height);
        // 系统行可检出：净化页可继续进入 skeleton/measure（未改 skeleton/measure）。
        CHECK_FALSE(page.systems.empty());
    }

    // 关闭去斜时同一 ±2° 图仍明确失败：修复靠救回去斜，不是放宽几何阈值。
    purify::PurifyOptions no_deskew = options;
    no_deskew.enable_deskew = false;
    const common::Image rotated =
        derive_rotated_page(original.value(), 2.0, "parade_rotate_p2deg_no_deskew.png");
    REQUIRE_FALSE(rotated.empty());
    const auto failed = purify::purify(rotated, profile, no_deskew);
    REQUIRE_FALSE(failed.ok());
    CHECK(failed.error().code == common::ErrorCode::kPurifyFailed);
    CHECK(failed.error().message.find("p_staff_spacing_unmeasurable") != std::string::npos);
}

TEST_CASE("purify API: 正常可测页不进入几何救回，输出与基线一致且去斜开关不改变字节",
          "[purify][api][rotation]") {
    const auto original = common::decode_image(repo_root() / "assessment" / "P" / "piano" /
                                               "parade" / "images" / "page_001.png");
    REQUIRE(original.ok());
    const recognition::ImageProfile profile = profile_of(recognition::InputClass::kP);
    const purify::PurifyOptions with_deskew = p_options();
    purify::PurifyOptions without_deskew = with_deskew;
    without_deskew.enable_deskew = false;

    const auto on = purify::purify(original.value(), profile, with_deskew);
    const auto off = purify::purify(original.value(), profile, without_deskew);
    REQUIRE(on.ok());
    REQUIRE(off.ok());
    const purify::PurifiedPage& on_page = on.value().pages.front();
    const purify::PurifiedPage& off_page = off.value().pages.front();

    // 正常页（0°、几何可测）走原顺序，不触发救回；固定既有基线尺寸/线距，且与关闭去斜一致。
    CHECK(on_page.image.width == 0);
    CHECK(on_page.image_width == kBaselinePageWidth);
    CHECK(on_page.image_height == kBaselinePageHeight);
    CHECK(on_page.image_width == off_page.image_width);
    CHECK(on_page.image_height == off_page.image_height);
    const std::vector<int> indices{0};
    const auto on_projected = purify::compose_pages(on.value(), indices, true);
    const auto off_projected = purify::compose_pages(off.value(), indices, true);
    REQUIRE(on_projected.ok());
    REQUIRE(off_projected.ok());
    CHECK(on_projected.value().front().image.pixels ==
          off_projected.value().front().image.pixels);
    REQUIRE(on.value().report.input_scale_events.size() == 1);
    REQUIRE(off.value().report.input_scale_events.size() == 1);
    CHECK(on.value().report.input_scale_events.front().estimated_deg == kBaselineStaffSpacing);
    CHECK(on.value().report.input_scale_events.front().target_deg == 20);
    CHECK(on.value().report.input_scale_events.front().code == "input_upscaled");
    CHECK(on.value().report.input_scale_events.front().scale ==
          Catch::Approx(20.0 / kBaselineStaffSpacing));
    CHECK(off.value().report.input_scale_events.front().estimated_deg == kBaselineStaffSpacing);
    CHECK(on.value().report.warnings.size() == off.value().report.warnings.size());
}

TEST_CASE("purify API: 开启去斜救回时不可测页仍返回 p_staff_spacing_unmeasurable",
          "[purify][api][rotation]") {
    const recognition::ImageProfile profile = profile_of(recognition::InputClass::kP);
    const purify::PurifyOptions options = p_options();
    REQUIRE(options.enable_deskew);

    // 纯白页与只有一条横线的页都凑不出 5 线组：估角候选为空/旋转后仍测不到，必须保留错误。
    for (const bool with_single_line : {false, true}) {
        INFO("single line " << with_single_line);
        const common::Image page = make_unmeasurable_page(400, 300, with_single_line);
        const auto result = purify::purify(page, profile, options);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kPurifyFailed);
        CHECK(result.error().message.find("p_staff_spacing_unmeasurable") != std::string::npos);
    }
}
