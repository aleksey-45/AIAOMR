// skeleton TAB 线组恢复：line_runs 的厚组 coverage 门槛会丢视频叠色/页缝附近的浅色 TAB 线，
// 这里用合成灰度页回归“1–2 根被丢时仍能补回完整 4 根”的行为。
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/skeleton/api.hpp"
#include "../../internal.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

constexpr uint8_t kPaper = 250;
constexpr uint8_t kInk = 60;
constexpr int kWidth = 400;

detail::Gray blank_page(int height) {
    detail::Gray gray;
    gray.width = kWidth;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(kWidth) * static_cast<std::size_t>(height),
                       kPaper);
    return gray;
}

void plot_row(detail::Gray& gray, int y, int thickness) {
    for (int row = y; row < y + thickness && row < gray.height; ++row) {
        for (int x = 0; x < kWidth; ++x) {
            gray.pixels[static_cast<std::size_t>(row) * kWidth + static_cast<std::size_t>(x)] =
                kInk;
        }
    }
}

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

std::vector<std::string> warning_codes(
    const std::vector<skeleton::SkeletonWarning>& warnings) {
    std::vector<std::string> codes;
    for (const auto& warning : warnings) {
        codes.push_back(warning.code);
    }
    return codes;
}

}  // namespace

TEST_CASE("skeleton lines: TAB 组丢 1 根浅色线时重扫补回 4 根", "[skeleton][lines]") {
    detail::Gray gray = blank_page(360);
    for (const int y : {40, 60, 80, 100, 120}) {
        plot_row(gray, y, 2);
    }
    plot_row(gray, 170, 2);      // TAB 4 根里 3 根正常
    plot_row(gray, 200, 2);
    plot_pale_row(gray, 230, 3); // 这根会被 line_runs 厚组门槛丢掉
    plot_row(gray, 260, 2);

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
    detail::Gray gray = blank_page(360);
    for (const int y : {40, 60, 80, 100, 120}) {
        plot_row(gray, y, 2);
    }
    plot_row(gray, 170, 2);
    plot_row(gray, 200, 2);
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

TEST_CASE("skeleton lines: 真截断的 TAB 组仍按 partial 处理不硬凑 4 根",
          "[skeleton][lines]") {
    detail::Gray gray = blank_page(360);
    for (const int y : {40, 60, 80, 100, 120}) {
        plot_row(gray, y, 2);
    }
    plot_row(gray, 170, 2);
    plot_row(gray, 200, 2);

    std::vector<skeleton::SkeletonWarning> warnings;
    const std::vector<detail::SystemCore> systems =
        detail::find_systems(gray, 0, warnings, skeleton::SkeletonThresholds{}, {});
    REQUIRE(systems.size() == 1);
    CHECK(systems[0].tab_lines.size() == 2);
    const std::vector<std::string> codes = warning_codes(warnings);
    CHECK(std::find(codes.begin(), codes.end(), "tab_band_partial") != codes.end());
    CHECK(std::find(codes.begin(), codes.end(), "tab_lines_recovered") == codes.end());
}
