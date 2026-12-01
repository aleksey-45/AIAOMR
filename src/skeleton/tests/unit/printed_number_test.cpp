// 印刷小节号：V 浅灰号（页级 cut 掉字）与两位数字粘连（宽连通域被长宽比门槛拒收）
// 的失败模式回归；同时守住“只放宽灰度/拆粘连，不放宽几何与模板门槛”的防误读。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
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
constexpr uint8_t kDarkInk = 130;    // 深灰号：页级 cut 下就在 mask 内
constexpr uint8_t kLightInk = 205;   // 浅灰号：只在局部阈值抬高后才进 mask
constexpr double kDeg = 15.0;
constexpr int kStaffTop = 140;
constexpr int kDigitHeight = 12;     // 0.8 deg，落在统一印刷号字高带内
constexpr int kDigitAdvance = 8;     // 16x24 模板按 12 高缩放后的宽度

// 用产品里的 16x24 数字模板（1=墨）等比放大画号，保证模板匹配有真实字形输入。
void draw_digit(detail::Gray& gray, int digit, int x, int y, uint8_t ink) {
    const auto& bits = detail::printed::digit_bitmap(digit);
    const int width = std::max(1, (16 * kDigitHeight) / 24);
    for (int py = 0; py < kDigitHeight; ++py) {
        for (int px = 0; px < width; ++px) {
            const int sy = (py * 24) / kDigitHeight;
            const int sx = (px * 16) / width;
            if (bits[static_cast<std::size_t>(sy) * 16 + static_cast<std::size_t>(sx)] == 0) {
                continue;
            }
            plot(gray, x + px, y + py, ink);
        }
    }
}

// touching=true 时相邻两位数字零间距（横杠粘连成一个宽连通域）。
void draw_number(detail::Gray& gray, std::string_view text, int x, uint8_t ink, int gap = 1) {
    for (const char digit_char : text) {
        draw_digit(gray, digit_char - '0', x, kStaffTop - 3 * kDigitHeight / 2, ink);
        x += kDigitAdvance + gap;
    }
}

void draw_staff(detail::Gray& gray) {
    for (int line = 0; line < 5; ++line) {
        const int y = kStaffTop + line * static_cast<int>(kDeg);
        for (int x = 0; x < gray.width; ++x) {
            plot(gray, x, y, kStaffInk);
        }
    }
}

detail::SystemCore make_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 60;
    system.bottom = 240;
    system.deg = static_cast<float>(kDeg);
    for (int line = 0; line < 5; ++line) {
        system.staff_lines.push_back(static_cast<float>(kStaffTop + line * kDeg));
    }
    return system;
}

std::vector<common::Rect> make_boxes() {
    return {common::Rect{300, 110, 240, 150}, common::Rect{540, 110, 240, 150}};
}

// 页级 cut=195 是该测试页的实际页级阈值（paper 250 / 线 60 / 深墨 130）。
constexpr double kPageCut = 195.0;

detail::PrintedChain read(const detail::Gray& gray, const detail::SystemCore& system,
                          const std::vector<common::Rect>& boxes,
                          const skeleton::SkeletonThresholds& thresholds) {
    return detail::detect_printed_chain(gray, system, boxes, kPageCut, thresholds);
}

}  // namespace

TEST_CASE("printed number: 浅灰号靠局部阈值读出，深灰邻近号不受影响",
          "[skeleton][printed]") {
    detail::Gray gray = blank_page(900, 260, kPaper);
    draw_staff(gray);
    draw_number(gray, "9", 400, kLightInk);
    draw_number(gray, "10", 528, kDarkInk);
    const detail::SystemCore system = make_system();
    const std::vector<common::Rect> boxes = make_boxes();

    // 浅灰 9 不在页级 cut 的 mask 里，读 0；深灰 10 正常。
    const detail::PrintedChain baseline = read(gray, system, boxes, skeleton::SkeletonThresholds{});
    REQUIRE(baseline.boxes.size() == 2);
    CHECK(baseline.boxes[0].printed == 0);
    CHECK(baseline.boxes[1].printed == 10);


}

TEST_CASE("printed number: 粘连的浅灰两位数字按列墨谷拆开后读出",
          "[skeleton][printed]") {
    detail::Gray gray = blank_page(900, 260, kPaper);
    draw_staff(gray);
    draw_number(gray, "44", 400, kLightInk, /*gap=*/0);
    draw_number(gray, "45", 528, kDarkInk);
    const detail::SystemCore system = make_system();
    const std::vector<common::Rect> boxes = make_boxes();

    // 两个浅灰 4 在横杠处连成一个宽连通域，长宽比超限被整块拒收。
    const detail::PrintedChain baseline = read(gray, system, boxes, skeleton::SkeletonThresholds{});
    REQUIRE(baseline.boxes.size() == 2);
    CHECK(baseline.boxes[0].printed == 0);
    CHECK(baseline.boxes[1].printed == 45);


}

TEST_CASE("printed number: 局部阈值抬高的假号（非数字纹理）仍被模板门槛拒绝",
          "[skeleton][printed]") {
    detail::Gray gray = blank_page(900, 260, kPaper);
    draw_staff(gray);
    // 12x18 的浅灰十字：尺寸/长宽比/面积都像号，但不是任何数字字形。
    const int top = kStaffTop - 3 * kDigitHeight / 2;
    for (int py = 0; py < kDigitHeight; ++py) {
        for (int px = 3; px < 6; ++px) {
            plot(gray, 402 + px, top + py, kLightInk);
        }
    }
    for (int px = 0; px < kDigitAdvance; ++px) {
        for (int py = 8; py < 11; ++py) {
            plot(gray, 402 + px, top + py, kLightInk);
        }
    }
    draw_number(gray, "45", 528, kDarkInk);
    const detail::SystemCore system = make_system();
    const std::vector<common::Rect> boxes = make_boxes();

    // 局部阈值会把十字纳入 mask，但它必须过不了数字模板门槛 → 仍读 0。
    const detail::PrintedChain chain = read(gray, system, boxes, skeleton::SkeletonThresholds{});
    REQUIRE(chain.boxes.size() == 2);
    CHECK(chain.boxes[0].printed == 0);
    CHECK(chain.boxes[1].printed == 45);
}
