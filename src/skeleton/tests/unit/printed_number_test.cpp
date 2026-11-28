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
#include "../../internal.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace common = aiaomr::common;

namespace {

constexpr uint8_t kPaper = 250;
constexpr uint8_t kStaffInk = 60;
constexpr uint8_t kDarkInk = 130;    // 深灰号：页级 cut 下就在 mask 内
constexpr uint8_t kLightInk = 205;   // 浅灰号：只在局部阈值抬高后才进 mask
constexpr double kDeg = 15.0;
constexpr int kStaffTop = 140;
constexpr int kDigitHeight = 18;     // 1.2 deg，落在 V 字高带 [0.95,1.45] 内
constexpr int kDigitAdvance = 12;    // 16x24 模板按 18 高缩放后的宽度

detail::Gray blank_page(int width, int height) {
    detail::Gray gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height),
                       kPaper);
    return gray;
}

void plot(detail::Gray& gray, int x, int y, uint8_t ink) {
    if (x < 0 || y < 0 || x >= gray.width || y >= gray.height) {
        return;
    }
    gray.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(gray.width) +
                static_cast<std::size_t>(x)] = ink;
}

// 用产品里的 16x24 数字模板（1=墨）等比放大画号，保证模板匹配有真实字形输入。
void draw_digit(detail::Gray& gray, int digit, int x, int y, uint8_t ink) {
    const auto bits = detail::text_digit_bitmap(digit);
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

skeleton::SkeletonThresholds fix_disabled() {
    skeleton::SkeletonThresholds thresholds;
    thresholds.printed.video_relaxed_number_cut = false;
    thresholds.printed.video_split_merged_digits = false;
    return thresholds;
}

skeleton::SkeletonThresholds fix_enabled() {
    skeleton::SkeletonThresholds thresholds;
    thresholds.printed.video_relaxed_number_cut = true;
    thresholds.printed.video_split_merged_digits = true;
    return thresholds;
}

// 页级 cut=195 是该测试页的实际页级阈值（paper 250 / 线 60 / 深墨 130）。
constexpr double kPageCut = 195.0;

detail::PrintedChain read(const detail::Gray& gray, const detail::SystemCore& system,
                          const std::vector<common::Rect>& boxes,
                          const skeleton::SkeletonThresholds& thresholds) {
    return detail::detect_printed_chain(gray, system, boxes, kPageCut, /*video_scale=*/true,
                                        thresholds);
}

}  // namespace

TEST_CASE("printed number: 浅灰号靠局部阈值读出，深灰邻近号不受影响",
          "[skeleton][printed]") {
    detail::Gray gray = blank_page(900, 260);
    draw_staff(gray);
    draw_number(gray, "9", 400, kLightInk);
    draw_number(gray, "10", 528, kDarkInk);
    const detail::SystemCore system = make_system();
    const std::vector<common::Rect> boxes = make_boxes();

    // 旧行为（补救开关关闭）：浅灰 9 不在页级 cut 的 mask 里，读 0；深灰 10 正常。
    const detail::PrintedChain baseline = read(gray, system, boxes, fix_disabled());
    REQUIRE(baseline.boxes.size() == 2);
    CHECK(baseline.boxes[0].printed == 0);
    CHECK(baseline.boxes[1].printed == 10);

    // 打开局部阈值：只补页级 cut 读不出的号，已读出的 10 保持不变。
    const detail::PrintedChain recovered = read(gray, system, boxes, fix_enabled());
    REQUIRE(recovered.boxes.size() == 2);
    CHECK(recovered.boxes[0].printed == 9);
    CHECK(recovered.boxes[1].printed == 10);
}

TEST_CASE("printed number: 粘连的浅灰两位数字按列墨谷拆开后读出",
          "[skeleton][printed]") {
    detail::Gray gray = blank_page(900, 260);
    draw_staff(gray);
    draw_number(gray, "44", 400, kLightInk, /*gap=*/0);
    draw_number(gray, "45", 528, kDarkInk);
    const detail::SystemCore system = make_system();
    const std::vector<common::Rect> boxes = make_boxes();

    // 旧行为：两个 4 在横杠处连成一个宽连通域，长宽比超限被整块拒收。
    const detail::PrintedChain baseline = read(gray, system, boxes, fix_disabled());
    REQUIRE(baseline.boxes.size() == 2);
    CHECK(baseline.boxes[0].printed == 0);
    CHECK(baseline.boxes[1].printed == 45);

    const detail::PrintedChain recovered = read(gray, system, boxes, fix_enabled());
    REQUIRE(recovered.boxes.size() == 2);
    CHECK(recovered.boxes[0].printed == 44);
    CHECK(recovered.boxes[1].printed == 45);
}

TEST_CASE("printed number: 局部阈值抬高的假号（非数字纹理）仍被模板门槛拒绝",
          "[skeleton][printed]") {
    detail::Gray gray = blank_page(900, 260);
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
    const detail::PrintedChain chain = read(gray, system, boxes, fix_enabled());
    REQUIRE(chain.boxes.size() == 2);
    CHECK(chain.boxes[0].printed == 0);
    CHECK(chain.boxes[1].printed == 45);
}

TEST_CASE("printed number: 视频粗体 1 的帽旗不被误读成 4（21 不读成 24）",
          "[skeleton][printed]") {
    detail::Gray gray = blank_page(900, 260);
    draw_staff(gray);
    // “2”用产品模板画；“1”用实测 V 粗体形状（顶部帽旗 + 右列竖干 + 底部衬线）——
    // 旧 P 细字体模板会把这种 1 匹配成 4（da_shi 行模式页 21→24）。
    draw_number(gray, "2", 400, kDarkInk);
    const int top = kStaffTop - 3 * kDigitHeight / 2;
    static const char* const kSerifOne[] = {
        ".....#", "....##", "...###", "..####", "######", "##...#",
        ".....#", ".....#", "....##", ".....#", ".....#", ".....#",
        ".....#", ".....#", ".....#", ".....#", ".....#", "....##"};
    for (int py = 0; py < 18; ++py) {
        for (int px = 0; px < 6; ++px) {
            if (kSerifOne[py][px] == '#') {
                plot(gray, 413 + px, top + py, kDarkInk);
            }
        }
    }
    const detail::SystemCore system = make_system();
    const std::vector<common::Rect> boxes = make_boxes();

    const detail::PrintedChain chain = read(gray, system, boxes, fix_enabled());
    REQUIRE(chain.boxes.size() == 2);
    CHECK(chain.boxes[0].printed == 21);
}

TEST_CASE("printed number: 单个 8 不会被当成粘连数字拆开", "[skeleton][printed]") {
    detail::Gray gray = blank_page(900, 260);
    draw_staff(gray);
    draw_number(gray, "8", 400, kLightInk);
    const detail::SystemCore system = make_system();
    const std::vector<common::Rect> boxes = make_boxes();

    const detail::PrintedChain baseline = read(gray, system, boxes, fix_disabled());
    CHECK(baseline.boxes[0].printed == 0);

    const detail::PrintedChain recovered = read(gray, system, boxes, fix_enabled());
    REQUIRE(recovered.boxes.size() == 2);
    CHECK(recovered.boxes[0].printed == 8);
}

