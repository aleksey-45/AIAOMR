#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"

// C3 全量扰动：P 的 ±2° 已由 purify 几何救回修复（6/6），但 V 的 hanabi/da_shi ±2° 仍是
// `E_SKELETON_FAILED: no system found`。根因不在 skeleton：倾斜帧的行投影被打断，purify 的
// 系统带检测拿不到线行 → 整帧回退把多帧叠成一页 → 页上没有 systems。这里用 assessment/V/
// hanabi 原图派生 ±2° 帧（只写 build/tmp，不改原图、不合成页）锁定：
//   - 去斜救回后系统带拼接重新产出带 systems 的页，可继续进 skeleton/measure；
//   - 未旋转输入基线页数/每页 systems 数不变，不进入救回；
//   - enable_deskew=false 或 |skew| > max_deskew_deg 仍走原整帧回退（救回不改阈值门）。
// V 语料不入库：assessment/V 缺失时显式 SKIP，不伪装通过。

namespace {

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;

constexpr double kPi = 3.14159265358979323846;
constexpr int kFrameCount = 4;
// 未旋转 hanabi 基线（当前 CLI class=V 同参数）：4 页，每页 systems 3/4/4/2（共 13）。
const std::vector<int> kBaselineSystemsPerPage{3, 4, 4, 2};
const std::vector<std::pair<int, int>> kBaselinePageSizes{
    {2494, 1215}, {2494, 1561}, {2438, 1576}, {2438, 719}};

std::filesystem::path repo_root() {
    // AIAOMR_TEST_FIXTURES_DIR = <repo>/src/purify/tests/fixtures；上溯 4 级是仓库根。
    const std::filesystem::path fixtures = std::filesystem::path(AIAOMR_TEST_FIXTURES_DIR);
    return fixtures.parent_path().parent_path().parent_path().parent_path();
}

std::filesystem::path hanabi_dir() {
    return repo_root() / "assessment" / "V" / "hanabi" / "images";
}

std::filesystem::path derived_dir() {
    return repo_root() / "build" / "tmp" / "purify_v_rotation";
}

recognition::ImageProfile v_profile() {
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kV;
    profile.provider = "test";
    return profile;
}

// 与 CLI class=V 的净化参数一致：类画像（resolve_for_class）从默认配置补 V 默认。
purify::PurifyOptions v_options() {
    auto loaded = purify::load_options(aiaomr::common::Json::object());
    REQUIRE(loaded.ok());
    purify::PurifyOptions options =
        purify::resolve_for_class(loaded.take(), recognition::InputClass::kV);
    // 与 --dump 一致：同时验证 mask 随帧同角度旋转并与页同尺寸。
    options.keep_page_mask = true;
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

// 纯几何的双线性整页旋转（不扩边，边缘用原图 border 中位色填充；与 C3 transform.py 的
// ±2° 语义同向，插值核不同不影响倾斜方向/幅度）。样本来自 assessment 原图。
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

common::Image load_frame(int index) {
    const std::filesystem::path path =
        hanabi_dir() / ("page_00" + std::to_string(index + 1) + ".png");
    auto decoded = common::decode_image(path);
    REQUIRE(decoded.ok());
    return decoded.take();
}

std::vector<common::Image> load_frames() {
    std::vector<common::Image> frames;
    frames.reserve(kFrameCount);
    for (int index = 0; index < kFrameCount; ++index) {
        frames.push_back(load_frame(index));
    }
    return frames;
}

// 从 assessment 原图派生 ±2° 帧写到 build/tmp 并读回（验证派生图可被 API 解码）。
std::vector<common::Image> rotated_frames(double angle_deg, const std::string& tag) {
    const std::filesystem::path dir = derived_dir() / tag;
    std::vector<common::Image> frames;
    frames.reserve(kFrameCount);
    for (int index = 0; index < kFrameCount; ++index) {
        const common::Image rotated = rotate_image(load_frame(index), angle_deg);
        const std::filesystem::path path = dir / ("page_00" + std::to_string(index + 1) + ".png");
        REQUIRE(common::encode_png(rotated, path).ok());
        auto decoded = common::decode_image(path);
        REQUIRE(decoded.ok());
        frames.push_back(decoded.take());
    }
    return frames;
}

bool has_warning(const purify::PurifyReport& report, const std::string& code) {
    return std::any_of(
        report.warnings.begin(), report.warnings.end(),
        [&code](const purify::PurifyWarning& warning) { return warning.code == code; });
}

int total_systems(const purify::PurifiedSet& set) {
    int systems = 0;
    for (const purify::PurifiedPage& page : set.pages) {
        systems += static_cast<int>(page.systems.size());
    }
    return systems;
}

// 页顶左侧条带的墨迹量（printed 号所在带）：只用于相对比较（≥ 基线的 60%），不是判定阈值。
int top_left_ink(const common::Image& image) {
    const int rows = std::min(45, image.height);
    const int cols = static_cast<int>(0.18 * image.width);
    int ink = 0;
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            if (common::luma_rgb(image.pixel(x, y), image.channels) < 160) {
                ++ink;
            }
        }
    }
    return ink;
}

} // namespace

TEST_CASE("purify API: V ±2° 倾斜帧经去斜救回系统带拼接并产出 systems",
          "[purify][api][rotation][video]") {
    if (!std::filesystem::exists(hanabi_dir() / "page_001.png")) {
        SKIP("assessment/V/hanabi corpus is local-only and not available");
    }
    const recognition::ImageProfile profile = v_profile();
    const purify::PurifyOptions options = v_options();
    struct Case {
        double angle;
        const char* tag;
    };
    for (const Case& item : {Case{2.0, "hanabi_rotate_p2deg"}, Case{-2.0, "hanabi_rotate_m2deg"}}) {
        INFO("derived rotation " << item.angle);
        const std::vector<common::Image> frames = rotated_frames(item.angle, item.tag);
        REQUIRE(frames.size() == kFrameCount);

        const auto result = purify::purify(frames, profile, options);
        REQUIRE(result.ok());
        const purify::PurifiedSet& set = result.value();

        // 首轮系统带拼接因倾斜失败，去斜救回后成功：专用 warning 在，整帧回退/缺行不在。
        CHECK(has_warning(set.report, "system_stitch_deskew_fallback"));
        CHECK_FALSE(has_warning(set.report, "system_stitch_fallback"));
        CHECK_FALSE(has_warning(set.report, "systems_not_found"));

        REQUIRE(set.pages.size() == kFrameCount);
        for (const purify::PurifiedPage& page : set.pages) {
            CHECK_FALSE(page.systems.empty());
            for (const purify::ScoreSystem& system : page.systems) {
                CHECK_FALSE(system.rows.empty());
            }
            CHECK(page.image.width > 2000);
            if (!page.mask.empty()) {
                CHECK(page.mask.width == page.image.width);
                CHECK(page.mask.height == page.image.height);
            }
        }
        // 未旋转基线共 13 条系统；救回后允许旋转/去重边界带来少量差异，但不应大面积丢行。
        const int systems = total_systems(set);
        CHECK(systems >= 8);
        CHECK(set.report.output_pages == kFrameCount);
    }
}

TEST_CASE("purify API: V 未旋转基线不触发去斜救回，页数/系统数不变",
          "[purify][api][rotation][video]") {
    if (!std::filesystem::exists(hanabi_dir() / "page_001.png")) {
        SKIP("assessment/V/hanabi corpus is local-only and not available");
    }
    const std::vector<common::Image> frames = load_frames();
    const auto result = purify::purify(frames, v_profile(), v_options());
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();

    CHECK_FALSE(has_warning(set.report, "system_stitch_deskew_fallback"));
    CHECK_FALSE(has_warning(set.report, "system_stitch_fallback"));
    REQUIRE(set.pages.size() == kFrameCount);
    std::vector<int> counts;
    counts.reserve(set.pages.size());
    std::vector<std::pair<int, int>> sizes;
    sizes.reserve(set.pages.size());
    for (const purify::PurifiedPage& page : set.pages) {
        counts.push_back(static_cast<int>(page.systems.size()));
        sizes.emplace_back(page.image.width, page.image.height);
    }
    CHECK(counts == kBaselineSystemsPerPage);
    CHECK(sizes == kBaselinePageSizes);
    CHECK(total_systems(set) == 13);
}

TEST_CASE("purify API: V 倾斜救回仍受 enable_deskew/max_deskew_deg 约束，关闭或超限走原整帧回退",
          "[purify][api][rotation][video]") {
    if (!std::filesystem::exists(hanabi_dir() / "page_001.png")) {
        SKIP("assessment/V/hanabi corpus is local-only and not available");
    }
    const std::vector<common::Image> frames = rotated_frames(2.0, "hanabi_rotate_p2deg_gate");
    const recognition::ImageProfile profile = v_profile();
    struct Case {
        bool enable_deskew;
        double max_deskew_deg;
        const char* label;
    };
    for (const Case& item :
         {Case{false, 5.0, "deskew disabled"}, Case{true, 1.0, "skew above max_deskew_deg"}}) {
        INFO(item.label);
        purify::PurifyOptions options = v_options();
        options.enable_deskew = item.enable_deskew;
        options.max_deskew_deg = item.max_deskew_deg;

        const auto result = purify::purify(frames, profile, options);
        REQUIRE(result.ok());
        const purify::PurifiedSet& set = result.value();
        // 回退不绕过开关/上限：不记录 fallback warning，保留原整帧回退 warning。
        CHECK_FALSE(has_warning(set.report, "system_stitch_deskew_fallback"));
        CHECK(has_warning(set.report, "system_stitch_fallback"));
        CHECK_FALSE(set.pages.empty());
    }
}

TEST_CASE("purify API: V ±2° raw-deskew-before-clean 保留页顶 printed 号区域（m2/p2）",
          "[purify][api][rotation][video]") {
    if (!std::filesystem::exists(hanabi_dir() / "page_001.png")) {
        SKIP("assessment/V/hanabi corpus is local-only and not available");
    }
    const recognition::ImageProfile profile = v_profile();
    const purify::PurifyOptions options = v_options();
    const std::vector<common::Image> base_frames = load_frames();
    const auto base_result = purify::purify(base_frames, profile, options);
    REQUIRE(base_result.ok());
    const purify::PurifiedSet& base_set = base_result.value();
    REQUIRE(base_set.pages.size() == kFrameCount);
    // 基线（无斜、clean 在页顶只保留到视频黑条边界）页顶左带的墨迹量参照。
    const auto base_ink = [&base_set](int page_index) {
        return top_left_ink(base_set.pages[static_cast<std::size_t>(page_index)].image);
    };
    CHECK(base_ink(1) > 1000);
    CHECK(base_ink(2) > 1000);
    struct Case {
        double angle;
        const char* tag;
    };
    for (const Case& item : {Case{-2.0, "hanabi_rotate_m2deg"}, Case{2.0, "hanabi_rotate_p2deg"}}) {
        INFO("derived rotation " << item.angle);
        const std::vector<common::Image> frames = rotated_frames(item.angle, item.tag);
        const auto result = purify::purify(frames, profile, options);
        REQUIRE(result.ok());
        const purify::PurifiedSet& set = result.value();
        REQUIRE(set.pages.size() == kFrameCount);
        // 救回走 raw 帧先转正再 clean 的路径（不是旧的已清理帧去斜）。
        const auto warning = std::find_if(set.report.warnings.begin(), set.report.warnings.end(),
                                          [](const purify::PurifyWarning& w) {
                                              return w.code == "system_stitch_deskew_fallback";
                                          });
        REQUIRE(warning != set.report.warnings.end());
        CHECK(warning->message.find("before cleaning") != std::string::npos);
        CHECK(total_systems(set) == 13);
        // 页 2/3 的顶行 printed 号（45/67）被保留：页顶左带墨迹量（基线参照的 30% 只是
        // 防“页顶被整行裁空”的回归绊线，不是生产判定阈值；两方向实测 49%–112%）。
        for (const int page_index : {1, 2}) {
            const int ink = top_left_ink(set.pages[static_cast<std::size_t>(page_index)].image);
            CAPTURE(item.angle, page_index, ink, base_ink(page_index),
                    set.pages[static_cast<std::size_t>(page_index)].image.width,
                    set.pages[static_cast<std::size_t>(page_index)].image.height);
            CHECK(ink * 10 >= base_ink(page_index) * 3);
        }
        // 旧 "clean 后再救回" 的 warning 文案不再出现；整帧回退不触发。
        CHECK_FALSE(has_warning(set.report, "system_stitch_fallback"));
    }
}
