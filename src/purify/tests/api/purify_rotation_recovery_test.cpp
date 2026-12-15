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
using aiaomr::test_support::fill_rect;

constexpr double kPi = 3.14159265358979323846;
constexpr int kParadeWidth = 1328;
constexpr int kParadeHeight = 428;
// 正常 parade 页的既有基线（CLI class=P 同参数；见 purify baseline report）。
constexpr int kBaselineStaffSpacing = 11;
constexpr int kBaselinePageWidth = 2068;
constexpr int kBaselinePageHeight = 731;

std::filesystem::path repo_root() {
    // AIAOMR_TEST_FIXTURES_DIR = <repo>/src/purify/tests/fixtures；上溯 4 级是仓库根。
    const std::filesystem::path fixtures = std::filesystem::path(AIAOMR_TEST_FIXTURES_DIR);
    return fixtures.parent_path().parent_path().parent_path().parent_path();
}

std::filesystem::path derived_dir() {
    return repo_root() / "build" / "tmp" / "purify_rotation";
}

recognition::ImageProfile profile_of(recognition::InputClass cls) {
    recognition::ImageProfile profile;
    profile.cls = cls;
    profile.provider = "test";
    return profile;
}

// 与 CLI class=P 的净化参数一致（configs/purify.toml + prepare_purify_options 的 P 覆盖）。
purify::PurifyOptions p_options() {
    purify::PurifyOptions options;
    options.enable_deskew = true;
    options.min_deskew_deg = 2.0;
    options.max_deskew_deg = 5.0;
    options.enable_denoise = false;
    options.input_max_side_px = 8192;
    options.page_max_side_px = 8192;
    options.min_staff_spacing_px = 20.0;
    options.max_staff_spacing_px = 30.0;
    options.detect_systems = true;
    return options;
}

uint8_t border_median(const common::Image& image, int channel) {
    std::vector<uint8_t> samples;
    samples.reserve(static_cast<std::size_t>((image.width + image.height) * 2));
    for (int x = 0; x < image.width; ++x) {
        samples.push_back(image.pixel(x, 0)[channel]);
        samples.push_back(image.pixel(x, image.height - 1)[channel]);
    }
    for (int y = 0; y < image.height; ++y) {
        samples.push_back(image.pixel(0, y)[channel]);
        samples.push_back(image.pixel(image.width - 1, y)[channel]);
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
}

// 只做纯几何的双线性整页旋转（不扩边，边缘用原图 border 中位色填充；与 C3 transform.py 的
// +2°/-2° 语义一致，插值核不同不影响倾斜方向与幅度）。样本来自 assessment 原图。
common::Image rotate_image(const common::Image& source, double angle_deg) {
    REQUIRE(source.channels == 3);
    common::Image out;
    out.width = source.width;
    out.height = source.height;
    out.channels = 3;
    out.pixels.assign(out.byte_size(), 255);
    uint8_t fill[3] = {border_median(source, 0), border_median(source, 1),
                       border_median(source, 2)};
    const double cx = (static_cast<double>(source.width) - 1.0) / 2.0;
    const double cy = (static_cast<double>(source.height) - 1.0) / 2.0;
    const double radians = angle_deg * kPi / 180.0;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    for (int y = 0; y < source.height; ++y) {
        for (int x = 0; x < source.width; ++x) {
            const double dx = static_cast<double>(x) - cx;
            const double dy = static_cast<double>(y) - cy;
            const double sx = cosine * dx + sine * dy + cx;
            const double sy = -sine * dx + cosine * dy + cy;
            const int x0 = static_cast<int>(std::floor(sx));
            const int y0 = static_cast<int>(std::floor(sy));
            uint8_t* destination = out.pixel(x, y);
            if (x0 < 0 || y0 < 0 || x0 >= source.width - 1 || y0 >= source.height - 1) {
                destination[0] = fill[0];
                destination[1] = fill[1];
                destination[2] = fill[2];
                continue;
            }
            const double fx = sx - static_cast<double>(x0);
            const double fy = sy - static_cast<double>(y0);
            const uint8_t* p00 = source.pixel(x0, y0);
            const uint8_t* p10 = source.pixel(x0 + 1, y0);
            const uint8_t* p01 = source.pixel(x0, y0 + 1);
            const uint8_t* p11 = source.pixel(x0 + 1, y0 + 1);
            for (int channel = 0; channel < 3; ++channel) {
                const double top = p00[channel] * (1.0 - fx) + p10[channel] * fx;
                const double bottom = p01[channel] * (1.0 - fx) + p11[channel] * fx;
                const double value = top * (1.0 - fy) + bottom * fy;
                destination[channel] =
                    static_cast<uint8_t>(std::clamp(std::lround(value), 0L, 255L));
            }
        }
    }
    return out;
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
    const auto original = common::decode_image(repo_root() / "assessment" / "P" / "parade" /
                                               "images" / "page_001.png");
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
        CHECK(page.image.channels == 3);
        // 放大到 20deg 后页面应明显大于原图；白边在收口处裁掉。
        CHECK(page.image.width > kParadeWidth);
        CHECK(page.image.height > kParadeHeight);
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
    const auto original = common::decode_image(repo_root() / "assessment" / "P" / "parade" /
                                               "images" / "page_001.png");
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
    CHECK(on_page.image.width == kBaselinePageWidth);
    CHECK(on_page.image.height == kBaselinePageHeight);
    CHECK(on_page.image.width == off_page.image.width);
    CHECK(on_page.image.height == off_page.image.height);
    CHECK(on_page.image.pixels == off_page.image.pixels);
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
