// 印刷号候选修复回归：band 只做定位，被左右边界切断的连通域恢复为完整字形（纵向截断不恢复）；
// 粘连的大号两位数字拆成两个候选字形，且拆分不改变正常高度数字的识别读数。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/glyph_match/glyph_match.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../internal/image.hpp"
#include "../../internal/printed.hpp"
#include "../../internal/system_detect.hpp"
#include "../../system/printed/chain.hpp"
#include "../../system/printed/internal.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace printed = aiaomr::skeleton::detail::printed;
namespace common = aiaomr::common;
using aiaomr::skeleton::test_support::blank_page;
using aiaomr::skeleton::test_support::plot;

namespace {

constexpr uint8_t kPaper = 250;
constexpr uint8_t kStaffInk = 60;
constexpr uint8_t kInk = 100;
constexpr double kCut = 195.0;
constexpr double kDeg = 15.0;
constexpr int kStaffTop = 140;

// 原生 16x24 数字模板逐像素画到页上（不缩放），笔画形状确定。
void draw_native_digit(detail::Gray& gray, int digit, int x, int y, uint8_t ink) {
    const auto& bits = common::glyph_match::digit_bitmap(digit);
    for (int py = 0; py < 24; ++py) {
        for (int px = 0; px < 16; ++px) {
            if (bits[static_cast<std::size_t>(py) * 16 + static_cast<std::size_t>(px)] != 0) {
                plot(gray, x + px, y + py, ink);
            }
        }
    }
}

// 按比例画数字模板：height/width 为字形外接框（模板墨迹铺满 16x24，缩放后铺满该框）。
void draw_scaled_digit(detail::Gray& gray, int digit, int x, int y, int height, int width,
                       uint8_t ink) {
    const auto& bits = common::glyph_match::digit_bitmap(digit);
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            const int sy = (py * 24) / height;
            const int sx = (px * 16) / width;
            if (bits[static_cast<std::size_t>(sy) * 16 + static_cast<std::size_t>(sx)] != 0) {
                plot(gray, x + px, y + py, ink);
            }
        }
    }
}

// 页上全部墨迹的外接框（空白页只有页级 cut 以下的笔画）。
common::Rect ink_box(const detail::Gray& gray) {
    int left = gray.width;
    int top = gray.height;
    int right = -1;
    int bottom = -1;
    for (int y = 0; y < gray.height; ++y) {
        for (int x = 0; x < gray.width; ++x) {
            if (gray.at(x, y) >= kCut) {
                continue;
            }
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    REQUIRE(right >= left);
    return common::Rect{left, top, right - left + 1, bottom - top + 1};
}

// 把页上 rect 区域按页级 cut 切成二值 mask 连同灰度一起装成 Glyph（与连通域产出同口径）。
printed::Glyph glyph_from_page(const detail::Gray& gray, const common::Rect& rect) {
    printed::Glyph glyph;
    glyph.rect = rect;
    glyph.mask = cv::Mat::zeros(rect.height, rect.width, CV_8UC1);
    glyph.gray = cv::Mat::zeros(rect.height, rect.width, CV_8UC1);
    for (int py = 0; py < rect.height; ++py) {
        for (int px = 0; px < rect.width; ++px) {
            const uint8_t value = gray.at(rect.x + px, rect.y + py);
            glyph.gray.at<uchar>(py, px) = value;
            if (value < kCut) {
                glyph.mask.at<uchar>(py, px) = 255;
            }
        }
    }
    return glyph;
}

void draw_staff(detail::Gray& gray) {
    for (int x = 0; x < gray.width; ++x) {
        for (int line = 0; line < 5; ++line) {
            plot(gray, x, kStaffTop + line * static_cast<int>(kDeg), kStaffInk);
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

const std::vector<common::Rect> kBoxes{common::Rect{300, 110, 240, 150},
                                       common::Rect{540, 110, 240, 150}};

bool rect_is(const common::Rect& rect, int x, int y, int width, int height) {
    return rect.x == x && rect.y == y && rect.width == width && rect.height == height;
}

} // namespace

TEST_CASE("printed candidate: 左右被 band 切断的连通域恢复为完整字形，纵向截断不恢复",
          "[skeleton][printed][candidate]") {
    detail::Gray gray = blank_page(240, 80, kPaper);
    draw_native_digit(gray, 4, 100, 20, kInk);
    const common::Rect full = ink_box(gray);
    REQUIRE(rect_is(full, 100, 20, 16, 24));
    // 谱线放在窗口之外：本用例只测恢复几何，不涉及擦线。
    const std::vector<float> lines{100.0f};

    // 完整字形：窗口四边都不切，bbox 与像素原样保留。
    const std::vector<printed::Glyph> intact =
        printed::component_glyphs(gray, kCut, 10, 60, 90, 160, lines);
    REQUIRE(intact.size() == 1);
    CHECK(rect_is(intact[0].rect, 100, 20, 16, 24));

    // 左边界切在字形中间（x0=108），窗口其余边在字形外 → 扩回整页同一连通域。
    const std::vector<printed::Glyph> cut_left =
        printed::component_glyphs(gray, kCut, 10, 60, 108, 160, lines);
    REQUIRE(cut_left.size() == 1);
    CHECK(rect_is(cut_left[0].rect, 100, 20, 16, 24));
    CHECK(cv::countNonZero(cut_left[0].mask != intact[0].mask) == 0);

    // 右边界切在字形中间（x1=106）同样恢复。
    const std::vector<printed::Glyph> cut_right =
        printed::component_glyphs(gray, kCut, 10, 60, 40, 106, lines);
    REQUIRE(cut_right.size() == 1);
    CHECK(rect_is(cut_right[0].rect, 100, 20, 16, 24));
    CHECK(cv::countNonZero(cut_right[0].mask != intact[0].mask) == 0);

    // 纵向切在字形中间（y0=30）：不恢复（扩回会吸进上方歌词/音符），保留窗口内片段。
    const std::vector<printed::Glyph> cut_vertical =
        printed::component_glyphs(gray, kCut, 30, 60, 90, 160, lines);
    REQUIRE(cut_vertical.size() == 1);
    CHECK(rect_is(cut_vertical[0].rect, 100, 30, 16, 14));
    CHECK(cut_vertical[0].rect.height < full.height);
}

TEST_CASE("printed candidate: 粘连两位数字只在超过正常印号字高带时拆分",
          "[skeleton][printed][candidate]") {
    // 大号粘连 "64"：27px 高 = 1.8deg（> 1.01deg 门），应拆成左右两个 18x27 字形。
    detail::Gray big = blank_page(80, 48, kPaper);
    draw_scaled_digit(big, 6, 10, 8, 27, 18, kInk);
    draw_scaled_digit(big, 4, 28, 8, 27, 18, kInk);
    const common::Rect big_box = ink_box(big);
    REQUIRE(rect_is(big_box, 10, 8, 36, 27));
    const printed::Glyph big_glyph = glyph_from_page(big, big_box);
    const std::vector<printed::Glyph> parts =
        printed::split_touching_digits(big_glyph, kDeg, 1.01, 2.60);
    REQUIRE(parts.size() == 2);
    // 两半分别贴住原字形左右端、竖向完整（高度不变），中间只重叠/丢 ≤2 列。
    CHECK(parts[0].rect.x == 10);
    CHECK(parts[0].rect.y == 8);
    CHECK(parts[0].rect.height == 27);
    CHECK(parts[1].rect.y == 8);
    CHECK(parts[1].rect.height == 27);
    CHECK(parts[1].rect.x + parts[1].rect.width == 46);
    CHECK((parts[0].rect.width >= 16 && parts[0].rect.width <= 20));
    CHECK((parts[1].rect.width >= 16 && parts[1].rect.width <= 20));
    CHECK(parts[1].rect.x - (parts[0].rect.x + parts[0].rect.width) <= 2);
    CHECK(cv::countNonZero(parts[0].mask) > 0);
    CHECK(cv::countNonZero(parts[1].mask) > 0);

    // 正常高度（12px = 0.8deg）的同形粘连数字：低于 1.01deg 门不拆（防 "H"/"w/bar" 误拆）。
    detail::Gray normal = blank_page(80, 48, kPaper);
    draw_scaled_digit(normal, 6, 10, 10, 12, 8, kInk);
    draw_scaled_digit(normal, 4, 18, 10, 12, 8, kInk);
    const common::Rect normal_box = ink_box(normal);
    REQUIRE(rect_is(normal_box, 10, 10, 16, 12));
    const printed::Glyph normal_glyph = glyph_from_page(normal, normal_box);
    CHECK(printed::split_touching_digits(normal_glyph, kDeg, 1.01, 2.60).empty());
    // 去掉高度门（0.35deg 起）才会拆：证明拒拆来自高度门而不是形状不可拆。
    CHECK(printed::split_touching_digits(normal_glyph, kDeg, 0.35, 2.60).size() == 2);
}

TEST_CASE("printed candidate: 大号 H 状宽字形（技巧文字）不被拆成数字候选",
          "[skeleton][printed][candidate]") {
    // 31px 高（2.07deg）、36px 宽（aspect 1.16）落在拆分几何门内；两个半字都像 1/4 但
    // 首名-次名模板分差不足 0.10（实测 0.07）→ 不拆，避免把 "H" 拆成 1+4/1+1。
    detail::Gray gray = blank_page(80, 60, kPaper);
    for (int y = 10; y < 41; ++y) {
        for (int x = 10; x < 16; ++x) {
            plot(gray, x, y, kInk);
        }
        for (int x = 40; x < 46; ++x) {
            plot(gray, x, y, kInk);
        }
    }
    for (int y = 20; y < 28; ++y) {
        for (int x = 10; x < 46; ++x) {
            plot(gray, x, y, kInk);
        }
    }
    const common::Rect box = ink_box(gray);
    REQUIRE(rect_is(box, 10, 10, 36, 31));
    const printed::Glyph glyph = glyph_from_page(gray, box);
    CHECK(printed::split_touching_digits(glyph, kDeg, 1.01, 2.60).empty());
}

TEST_CASE("printed candidate: 正常高度粘连两位数字不产生小节号读数，大号只拆候选不改变读数",
          "[skeleton][printed][candidate]") {
    const detail::SystemCore system = make_system();
    const skeleton::SkeletonThresholds thresholds;

    // 正常高度粘连 "64"（0.8deg）：不拆 → 宽字形被长宽比门拒收，不读成 64。
    detail::Gray normal = blank_page(900, 260, kPaper);
    draw_staff(normal);
    draw_scaled_digit(normal, 6, 300, 122, 12, 8, kInk);
    draw_scaled_digit(normal, 4, 308, 122, 12, 8, kInk);
    CHECK(printed::number_tokens(normal, kCut, system, kBoxes, thresholds).empty());
    // 候选导出打开拆分也不拆正常高度（0.8deg < 1.01deg 门），不会把 "H"/"w/bar" 类文字拆成数字。
    CHECK(printed::number_tokens(normal, kCut, system, kBoxes, thresholds, true).empty());
    const detail::PrintedChain normal_chain =
        detail::detect_printed_chain(normal, system, kBoxes, kCut, thresholds);
    REQUIRE(normal_chain.boxes.size() == 2);
    CHECK(normal_chain.boxes[0].printed == 0);

    // 大号粘连 "64"（27px = 1.8deg）：拆成两个候选字形，但超出字号带 → 仍不读成小节号。
    detail::Gray big = blank_page(900, 260, kPaper);
    draw_staff(big);
    draw_scaled_digit(big, 6, 300, 108, 27, 18, kInk);
    draw_scaled_digit(big, 4, 318, 108, 27, 18, kInk);
    // 生产读数路径不拆：宽字形过不了长宽比门 → 无 token、读数仍为 0。
    CHECK(printed::number_tokens(big, kCut, system, kBoxes, thresholds).empty());
    const std::vector<printed::Token> big_tokens =
        printed::number_tokens(big, kCut, system, kBoxes, thresholds, true);
    REQUIRE(big_tokens.size() == 1);
    CHECK(big_tokens[0].glyphs.size() == 2);
    CHECK(big_tokens[0].glyphs[0].rect.x == 300);
    CHECK(big_tokens[0].glyphs[0].rect.y == 108);
    CHECK(big_tokens[0].glyphs[0].rect.height == 27);
    CHECK(big_tokens[0].glyphs[1].rect.y == 108);
    CHECK(big_tokens[0].glyphs[1].rect.height == 27);
    CHECK(big_tokens[0].glyphs[1].rect.x + big_tokens[0].glyphs[1].rect.width == 336);
    CHECK(big_tokens[0].glyphs[0].rect.width <= 20);
    CHECK(big_tokens[0].glyphs[1].rect.width <= 20);
    // 拆出的两字仍可读成 "64"，但字高 1.8deg 超出印号字高带 → size_ok=false，不写读数。
    CHECK(big_tokens[0].value == 64);
    CHECK_FALSE(big_tokens[0].size_ok);
    const detail::PrintedChain big_chain =
        detail::detect_printed_chain(big, system, kBoxes, kCut, thresholds);
    REQUIRE(big_chain.boxes.size() == 2);
    CHECK(big_chain.boxes[0].printed == 0);

    // 训练候选导出（collect_number_training_glyphs）走 split_wide：产出两个单字候选。
    const std::vector<detail::TrainingGlyphSample> exported =
        detail::collect_number_training_glyphs(big, system, kBoxes, kCut, thresholds);
    REQUIRE(exported.size() == 2);
    CHECK(exported[0].box.y == 108);
    CHECK(exported[0].box.height == 27);
    CHECK(exported[1].box.y == 108);
    CHECK(exported[1].box.height == 27);
    CHECK(exported[0].box.x == 300);
    CHECK(exported[1].box.x + exported[1].box.width == 336);
    CHECK((exported[0].box.width >= 16 && exported[0].box.width <= 20));
    CHECK((exported[1].box.width >= 16 && exported[1].box.width <= 20));
}
