// TAB 品数字 "1" 与括号的形状区分：窄高的 "1"（视频字体 h≈0.86 spacing）落在括号尺寸包络内，
// 只按宽高会被当括号剥掉，整格丢音（da_shi 曾整首 83 个 1 全部丢失，且 "10"/"12" 被读成 "0"/"2"）。
#include <algorithm>
#include <cstdint>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../tab/tab_digits.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail;

namespace {

// 白底黑墨画布；写像素时三通道同值（gray_of 走 BT.601）。
struct ImageCanvas {
    common::Image image;

    ImageCanvas(int width, int height) {
        image.width = width;
        image.height = height;
        image.channels = 3;
        image.pixels.assign(image.byte_size(), 255);
    }

    void set(int x, int y, uint8_t value = 0) {
        if (x < 0 || x >= image.width || y < 0 || y >= image.height) {
            return;
        }
        uint8_t* pixel = image.pixel(x, y);
        pixel[0] = value;
        pixel[1] = value;
        pixel[2] = value;
    }

    void rect(int x, int y, int width, int height, uint8_t value = 0) {
        for (int row = y; row < y + height; ++row) {
            for (int column = x; column < x + width; ++column) {
                set(column, row, value);
            }
        }
    }
};

constexpr double kSpacing = 29.0;

std::vector<float> tab_lines() {
    return {20.0f, 49.0f, 78.0f, 107.0f};
}

// 4 条 TAB 弦线；数字处弦线断开（与真实谱面一致）。
void paint_tab_lines(ImageCanvas* canvas, int gap_x0, int gap_x1) {
    for (const float line : tab_lines()) {
        const int y = static_cast<int>(line);
        for (int x = 10; x < canvas->image.width - 10; ++x) {
            if (x >= gap_x0 && x <= gap_x1) {
                continue;
            }
            canvas->set(x, y);
        }
    }
}

} // namespace

TEST_CASE("tab paren: 窄高品数字 1 不是括号（竖笔 vs 弧线）", "[measure][tab][digits][paren]") {
    const measure::MeasureThresholds thresholds;
    // da_shi 视频字体的 "1"：w=10px(0.345 spacing)、h=25px(0.86 spacing)、单列墨迹≈全高。
    CHECK_FALSE(detail::is_paren_shaped(10, 25, 25, kSpacing, thresholds));
    // 真实括号弧：w=7、h=35、单列墨迹只有 2–3px（弧线没有贯穿全高的竖笔）。
    CHECK(detail::is_paren_shaped(7, 35, 3, kSpacing, thresholds));
    // 尺寸包络之外的竖笔/窄块仍不是括号。
    CHECK_FALSE(detail::is_paren_shaped(12, 14, 14, kSpacing, thresholds)); // 太矮
    CHECK_FALSE(detail::is_paren_shaped(20, 30, 3, kSpacing, thresholds));  // 太宽
}

TEST_CASE("tab digits: 合成 TAB 带里的窄高 \"1\" 能读成品数 1", "[measure][tab][digits][paren]") {
    ImageCanvas canvas(200, 150);
    paint_tab_lines(&canvas, 80, 98);
    // "1"：竖笔 + 顶部左起笔 + 底部横衬线（w=10、h=25，落在数字块尺寸带内）。
    canvas.rect(88, 37, 3, 25);
    canvas.rect(85, 37, 4, 2);
    canvas.rect(85, 60, 10, 2);
    const measure::MeasureContext context{/*strings=*/4, /*time_beats=*/0, /*time_beat_type=*/0};
    const measure::ReadOptions options;
    const detail::TabScan scan =
        detail::scan_tab_digits(canvas.image, tab_lines(), context, options);
    REQUIRE(scan.reason.empty());
    REQUIRE(scan.blocks.size() == 1);
    const detail::TabBlock& block = scan.blocks.front();
    CHECK(block.readable);
    CHECK(block.value == 1);
    CHECK(block.string == 3); // 弦线 index 1（0=最上弦）→ 4 弦谱的第 3 弦
    CHECK_FALSE(block.tied);
}