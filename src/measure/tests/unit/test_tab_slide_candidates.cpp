// TAB 滑弦斜线候选剔除：全高斜线（与品数字等高、宽高比近 1）不能落成品数字形候选。
// 若落成候选，它会与相邻数字并块使整块不可读、丢列，并挡住 Hough 斜线与数字块的绑定。
#include <cstdint>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../tab/tab_digits.hpp"
#include "../../tab/tab_digits_internal.hpp"
#include "../../tab/tab_slides.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail;

namespace {

// 白底黑墨画布；三通道同值（gray_of 走 BT.601）。
struct ImageCanvas {
    common::Image image;

    ImageCanvas(int width, int height) {
        image.width = width;
        image.height = height;
        image.channels = 3;
        image.pixels.assign(image.byte_size(), 255);
    }

    void rect(int x, int y, int width, int height, uint8_t value = 0) {
        for (int row = y; row < y + height; ++row) {
            for (int column = x; column < x + width; ++column) {
                if (column < 0 || column >= image.width || row < 0 || row >= image.height) {
                    continue;
                }
                uint8_t* pixel = image.pixel(column, row);
                pixel[0] = value;
                pixel[1] = value;
                pixel[2] = value;
            }
        }
    }
};

constexpr double kSpacing = 30.0;

std::vector<float> tab_lines() {
    return {20.0f, 50.0f, 80.0f, 110.0f};
}

// 4 条 TAB 弦线；给数字/斜线留出整段空白（真实谱面在字形处断线）。
void paint_tab_lines(ImageCanvas* canvas, int gap_x0, int gap_x1) {
    for (const float line : tab_lines()) {
        const int y = static_cast<int>(line);
        for (int x = 10; x < canvas->image.width - 10; ++x) {
            if (x >= gap_x0 && x <= gap_x1) {
                continue;
            }
            canvas->rect(x, y, 1, 1);
        }
    }
}

detail::Candidate candidate(int x, int width, int height, int line = 1) {
    detail::Candidate value;
    value.x = x;
    value.y = 37;
    value.width = width;
    value.height = height;
    value.line = line;
    return value;
}

} // namespace

TEST_CASE("tab slide candidates: 全高斜线按宽高比剔除，品数字形与闷音 X 保留",
          "[measure][tab][digits][slides]") {
    // 同弦候选：两个品数字形 16x25、全高斜线 24x25（宽高比 0.96）、闷音 X 20x24（0.83）、
    // 矮斜线 18x19。旧判据只剔除“比中位高明显矮”的矮斜线，全高斜线会漏网。
    std::vector<detail::Candidate> candidates;
    candidates.push_back(candidate(0, 16, 25));
    candidates.push_back(candidate(20, 16, 25));
    candidates.push_back(candidate(40, 24, 25));
    candidates.push_back(candidate(70, 20, 24));
    candidates.push_back(candidate(100, 18, 19));

    const measure::MeasureThresholds thresholds;
    detail::filter_slide_candidates(candidates, tab_lines(), thresholds.tab_digits);

    REQUIRE(candidates.size() == 3);
    std::vector<int> kept_x;
    for (const detail::Candidate& kept : candidates) {
        kept_x.push_back(kept.x);
    }
    CHECK(kept_x == std::vector<int>{0, 20, 70});
}

TEST_CASE("tab slide candidates: 与品数字等高的斜线不入块、不并块，滑音仍绑定到数字",
          "[measure][tab][digits][slides]") {
    ImageCanvas canvas(240, 150);
    paint_tab_lines(&canvas, 50, 140);
    // 全高 "/"（w=24、h=24，宽高比 1.0；与品数字等高）：x 56..80、y 37..61。
    for (int step = 0; step < 12; ++step) {
        canvas.rect(56 + step * 2, 61 - step * 2, 2, 2);
    }
    // 品数字 "1"（w=10、h=25）：x 85..95、y 37..62；与斜线间隙 5 <= glyph_gap(10.5)。
    canvas.rect(88, 37, 3, 25);
    canvas.rect(85, 37, 4, 2);
    canvas.rect(85, 60, 10, 2);

    const measure::MeasureContext context{/*strings=*/4, /*time_beats=*/0, /*time_beat_type=*/0};
    const measure::ReadOptions options;
    const detail::TabScan scan =
        detail::scan_tab_digits(canvas.image, tab_lines(), context, options);
    REQUIRE(scan.reason.empty());
    REQUIRE(scan.blocks.size() == 1);
    CHECK(scan.blocks.front().readable);
    CHECK(scan.blocks.front().value == 1);

    const std::vector<detail::TabSlide> slides = detail::detect_tab_slides(
        canvas.image, tab_lines(), scan.blocks, scan.spacing, options.thresholds);
    REQUIRE(slides.size() == 1);
    CHECK(slides.front().block_index == 0);
    CHECK(slides.front().side_left);
    CHECK(slides.front().up);
}
