// skeleton TAB 线组恢复：line_runs 的厚组 coverage 门槛会丢视频叠色/页缝附近的浅色 TAB 线，
// 这里用合成灰度页回归“1–2 根被丢时仍能补回完整 4 根”的行为。
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../internal/image.hpp"
#include "../../internal/system_detect.hpp"

using aiaomr::skeleton::test_support::blank_page;
using aiaomr::skeleton::test_support::plot;
using aiaomr::skeleton::test_support::plot_row;

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

constexpr uint8_t kPaper = 250;
constexpr uint8_t kInk = 60;
constexpr int kWidth = 400;

// 浅色/被叠色的线：3–4 px 厚、每 5 个像素缺 1 个墨点 → coverage≈0.80。
// line_runs 的厚组分支只保留 coverage>=0.85 的行，所以这种线会被整根丢掉。
void plot_pale_row(detail::Gray& gray, int y, int thickness) {
    for (int row = y; row < y + thickness && row < gray.height; ++row) {
        for (int x = 0; x < kWidth; ++x) {
            if (x % 5 == 0) {
                continue;
            }
            gray.pixels[static_cast<std::size_t>(row) * kWidth + static_cast<std::size_t>(x)] =
                kInk;
        }
    }
}

std::vector<std::string> warning_codes(const std::vector<skeleton::SkeletonWarning>& warnings) {
    std::vector<std::string> codes;
    for (const auto& warning : warnings) {
        codes.push_back(warning.code);
    }
    return codes;
}

} // namespace

TEST_CASE("skeleton lines: TAB 组丢 1 根浅色线时重扫补回 4 根", "[skeleton][lines]") {
    detail::Gray gray = blank_page(kWidth, 360, kPaper);
    for (const int y : {40, 60, 80, 100, 120}) {
        plot_row(gray, y, 2, kInk);
    }
    plot_row(gray, 170, 2, kInk); // TAB 4 根里 3 根正常
    plot_row(gray, 200, 2, kInk);
    plot_pale_row(gray, 230, 3); // 这根会被 line_runs 厚组门槛丢掉
    plot_row(gray, 260, 2, kInk);

    std::vector<skeleton::SkeletonWarning> warnings;
    const std::vector<detail::SystemCore> systems =
        detail::find_systems(gray, 0, warnings, skeleton::SkeletonThresholds{}, {});
    REQUIRE(systems.size() == 1);
    CHECK(systems[0].staff_lines.size() == 5);
    REQUIRE(systems[0].tab_lines.size() == 4);
    CHECK(std::find(systems[0].tab_lines.begin(), systems[0].tab_lines.end(), 231.0f) !=
          systems[0].tab_lines.end());
    const std::vector<std::string> codes = warning_codes(warnings);
    CHECK(std::find(codes.begin(), codes.end(), "tab_lines_recovered") != codes.end());
    CHECK(std::find(codes.begin(), codes.end(), "tab_band_partial") == codes.end());
}

TEST_CASE("skeleton lines: TAB 组丢 2 根浅色线时重扫补回 4 根", "[skeleton][lines]") {
    detail::Gray gray = blank_page(kWidth, 360, kPaper);
    for (const int y : {40, 60, 80, 100, 120}) {
        plot_row(gray, y, 2, kInk);
    }
    plot_row(gray, 170, 2, kInk);
    plot_row(gray, 200, 2, kInk);
    plot_pale_row(gray, 230, 3);
    plot_pale_row(gray, 260, 3);

    std::vector<skeleton::SkeletonWarning> warnings;
    const std::vector<detail::SystemCore> systems =
        detail::find_systems(gray, 0, warnings, skeleton::SkeletonThresholds{}, {});
    REQUIRE(systems.size() == 1);
    REQUIRE(systems[0].tab_lines.size() == 4);
    const std::vector<std::string> codes = warning_codes(warnings);
    CHECK(std::find(codes.begin(), codes.end(), "tab_lines_recovered") != codes.end());
}

// 回归：staff-only 页（无 TAB 带）显式给 layout_rows={staff} 时，5 根线就应成系统；
// 之前统一的 runs.size() < staff_lines+1 门槛会把这类页判成 no_system。
TEST_CASE("skeleton lines: staff-only 布局用 5 根线即可成系统", "[skeleton][lines]") {
    detail::Gray gray = blank_page(kWidth, 240, kPaper);
    for (const int y : {40, 60, 80, 100, 120}) {
        plot_row(gray, y, 2, kInk);
    }

    std::vector<skeleton::SkeletonWarning> warnings;
    const std::vector<detail::SystemCore> systems = detail::find_systems(
        gray, 0, warnings, skeleton::SkeletonThresholds{}, {skeleton::RowKind::kStaff});
    REQUIRE(systems.size() == 1);
    REQUIRE(systems[0].staff_lines.size() == 5);
    CHECK(systems[0].tab_lines.empty());
    const std::vector<std::string> codes = warning_codes(warnings);
    CHECK(std::find(codes.begin(), codes.end(), "no_system") == codes.end());
}

TEST_CASE("skeleton lines: 真截断的 TAB 组仍按 partial 处理不硬凑 4 根", "[skeleton][lines]") {
    detail::Gray gray = blank_page(kWidth, 360, kPaper);
    for (const int y : {40, 60, 80, 100, 120}) {
        plot_row(gray, y, 2, kInk);
    }
    plot_row(gray, 170, 2, kInk);
    plot_row(gray, 200, 2, kInk);

    std::vector<skeleton::SkeletonWarning> warnings;
    const std::vector<detail::SystemCore> systems =
        detail::find_systems(gray, 0, warnings, skeleton::SkeletonThresholds{}, {});
    REQUIRE(systems.size() == 1);
    CHECK(systems[0].tab_lines.size() == 2);
    const std::vector<std::string> codes = warning_codes(warnings);
    CHECK(std::find(codes.begin(), codes.end(), "tab_band_partial") != codes.end());
    CHECK(std::find(codes.begin(), codes.end(), "tab_lines_recovered") == codes.end());
}

// 回归：P 归一化到 deg≈30 后，斜梁的横切行覆盖率会越过多年前按 deg≈17 标定的 0.60，
// 但它是“多段短暗段”（每段 ~60px），不是水平长线。若参与线组，会插进五线等距序列，
// 使 find_staff 找不到整条系统（staff_gallery bar23 丢失的根因）。
TEST_CASE("skeleton lines: 高覆盖但非连续的斜梁横切行不参与线组", "[skeleton][lines]") {
    detail::Gray gray = blank_page(kWidth, 360, kPaper);
    // 五线间距 30px（deg=30）；TAB 弦距 45px（1.5deg），五线末到 TAB 首 60px（2deg）。
    for (const int y : {20, 50, 80, 110, 140}) {
        plot_row(gray, y, 2, kInk);
    }
    for (const int y : {200, 245, 290, 335}) {
        plot_row(gray, y, 2, kInk);
    }
    // 斜梁横切行：5 段各 60px（覆盖率 0.75 > 0.60），最长连续段只有 60px（< 0.5 行宽）。
    for (const int y : {65, 95}) {
        for (int segment = 0; segment < 5; ++segment) {
            for (int x = segment * 80; x < segment * 80 + 60; ++x) {
                plot(gray, x, y, kInk);
            }
        }
    }

    std::vector<skeleton::SkeletonWarning> warnings;
    const std::vector<detail::SystemCore> systems =
        detail::find_systems(gray, 0, warnings, skeleton::SkeletonThresholds{}, {});
    REQUIRE(systems.size() == 1);
    REQUIRE(systems[0].staff_lines.size() == 5);
    // 2px 粗线的 run 中心在 y+0.5，LineRun::row() 四舍五入到 y+1。
    CHECK(systems[0].staff_lines == std::vector<float>{21.0f, 51.0f, 81.0f, 111.0f, 141.0f});
    REQUIRE(systems[0].tab_lines.size() == 4);
    CHECK(systems[0].tab_lines == std::vector<float>{201.0f, 246.0f, 291.0f, 336.0f});
}
