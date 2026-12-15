// 印刷号浅灰兜底的字高上限：V 号在 deg=17 时为 20–21px（约 1.18–1.24deg），旧 1.20 上限会把
// 21px 字形整 token 拒收；上限放宽到计数大字最小字高 1.40deg 后应恢复，同时 43–44px 的
// 计数大字（约 2.5deg）与 ≥1.40deg 的字形不得被浅灰兜底当作印刷号。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../internal/image.hpp"
#include "../../internal/printed.hpp"
#include "../../internal/system_detect.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
using aiaomr::skeleton::test_support::blank_page;
using aiaomr::skeleton::test_support::plot;
namespace common = aiaomr::common;

namespace {

constexpr uint8_t kPaper = 250;
constexpr uint8_t kStaffInk = 60;
constexpr uint8_t kLightInk = 205; // 页级 cut 下不进 mask，只在局部阈值抬高后可读
constexpr double kPageCut = 195.0;
constexpr int kStaffTop = 140;
constexpr int kBoxGap = 400;
constexpr int kPageWidth = 900;
constexpr int kPageHeight = 280;

int digit_width(int height) {
    return std::max(1, (16 * height) / 24);
}

// 用产品里的 16x24 数字模板（1=墨）等比放大画号，保证模板匹配有真实字形输入。
void draw_digit(detail::Gray& gray, int digit, int x, int y, int height, uint8_t ink) {
    const auto& bits = detail::printed::digit_bitmap(digit);
    const int width = digit_width(height);
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            const int sy = (py * 24) / height;
            const int sx = (px * 16) / width;
            if (bits[static_cast<std::size_t>(sy) * 16 + static_cast<std::size_t>(sx)] == 0) {
                continue;
            }
            plot(gray, x + px, y + py, ink);
        }
    }
}

// 在 x 起画一串同高数字（字间留 1px 空隙，避免并入同一连通域），返回 token 中心 x；
// 底边位置与生产号带一致（距谱线上线约 0.47deg）。
double draw_number(detail::Gray& gray, std::string_view text, int x, int height, uint8_t ink,
                   double deg) {
    const int start = x;
    const int bottom = kStaffTop - 1 - static_cast<int>(0.45 * deg);
    for (const char ch : text) {
        draw_digit(gray, ch - '0', x, bottom - height, height, ink);
        x += digit_width(height) + 1;
    }
    return (start + (x - 1)) / 2.0;
}

void draw_staff(detail::Gray& gray, double deg) {
    for (int line = 0; line < 5; ++line) {
        const int y = kStaffTop + static_cast<int>(std::lround(line * deg));
        for (int x = 0; x < gray.width; ++x) {
            plot(gray, x, y, kStaffInk);
        }
    }
}

detail::SystemCore make_system(double deg) {
    detail::SystemCore system;
    system.page = 0;
    system.top = 60;
    system.bottom = 250;
    system.deg = static_cast<float>(deg);
    for (int line = 0; line < 5; ++line) {
        system.staff_lines.push_back(
            static_cast<float>(kStaffTop + static_cast<int>(std::lround(line * deg))));
    }
    return system;
}

// 与 find_measure_boxes 的 pre-cut 口径一致：首格从系统左竖线开始，其余格从分界竖线开始。
std::vector<common::Rect> make_boxes() {
    return {common::Rect{100, 60, kBoxGap - 100, 190}, common::Rect{kBoxGap, 60, 300, 190}};
}

detail::PrintedChain read(const detail::Gray& gray, const detail::SystemCore& system,
                          const std::vector<common::Rect>& boxes) {
    return detail::detect_printed_chain(gray, system, boxes, kPageCut,
                                        skeleton::SkeletonThresholds{});
}

} // namespace

TEST_CASE("printed number: deg=17 下 21px 浅灰号仍可读出（V 浅灰兜底字高上限）",
          "[skeleton][printed]") {
    // deg=18 是 legacy sys9 的尺度（21/18=1.17deg，旧上限下可读）；deg=17 是 purify 系统尺度
    // （21/17=1.24deg），旧上限 1.20 会整 token 拒收。两种尺度都应按 72/84 读出。
    for (const double deg : {17.0, 18.0}) {
        detail::Gray gray = blank_page(kPageWidth, kPageHeight, kPaper);
        draw_staff(gray, deg);
        draw_number(gray, "72", 112, 21, kLightInk, deg); // 首格弱锚定（header 右缘号）
        draw_number(gray, "84", 385, 21, kLightInk, deg); // 锚定到第二格左缘（小节线）
        const detail::SystemCore system = make_system(deg);
        const std::vector<common::Rect> boxes = make_boxes();

        const detail::PrintedChain chain = read(gray, system, boxes);
        REQUIRE(chain.boxes.size() == 2);
        CHECK(chain.boxes[0].printed == 72);
        CHECK(chain.boxes[1].printed == 84);
    }
}

TEST_CASE("printed number: 计数大字（43–44px）不被浅灰兜底当作印刷号", "[skeleton][printed]") {
    const double deg = 17.0;
    for (const int height : {43, 44}) {
        detail::Gray gray = blank_page(kPageWidth, kPageHeight, kPaper);
        draw_staff(gray, deg);
        // 两位计数大字落在首格弱锚定区且底边在号带内；只靠字高上限把它挡在印刷号之外。
        draw_number(gray, "12", 150, height, kLightInk, deg);
        const detail::SystemCore system = make_system(deg);
        const std::vector<common::Rect> boxes = make_boxes();

        const detail::PrintedChain chain = read(gray, system, boxes);
        REQUIRE(chain.boxes.size() == 2);
        CHECK(chain.boxes[0].printed == 0);
        CHECK(chain.boxes[1].printed == 0);
    }
}

TEST_CASE("printed number: 浅灰兜底字高上限停在计数大字最小字高", "[skeleton][printed]") {
    const double deg = 17.0;
    const double count_min = skeleton::SkeletonThresholds{}.count.digit_min_height_deg;
    // 23px/17=1.35deg 在计数最小字高之下，应作为印刷号读出；24px/17=1.41deg 达到计数带，
    // 不得被印刷号兜底接收。两者共同钉住上限＝Count::digit_min_height_deg，而非宽搜带上限。
    REQUIRE(23.0 / deg < count_min);
    REQUIRE(24.0 / deg > count_min);
    for (const int height : {23, 24}) {
        detail::Gray gray = blank_page(kPageWidth, kPageHeight, kPaper);
        draw_staff(gray, deg);
        draw_number(gray, "8", 150, height, kLightInk, deg);
        const detail::SystemCore system = make_system(deg);
        const std::vector<common::Rect> boxes = make_boxes();

        const detail::PrintedChain chain = read(gray, system, boxes);
        REQUIRE(chain.boxes.size() == 2);
        CHECK(chain.boxes[0].printed == (height == 23 ? 8 : 0));
        CHECK(chain.boxes[1].printed == 0);
    }
}
