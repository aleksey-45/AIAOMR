#include "tab_digits.hpp"

#include <algorithm>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {
namespace {

// 括号判据：统一一套 deg 包络，不按 P/V 切换；括号应窄而高。
constexpr double kParenMinHeightDeg = 0.80;
constexpr double kParenMaxHeightDeg = 1.60;
constexpr double kParenMaxWidthDeg = 0.35;
// 括号是弧线，没有贯穿全高的竖笔；品数字 "1" 是竖笔（单列墨迹高度≈全高）。
constexpr double kParenMaxColumnInkRatio = 0.92;

} // namespace

bool is_paren_shaped(int width, int height, int max_column_ink, double spacing,
                     const MeasureThresholds& thresholds) {
    (void)thresholds;
    if (spacing <= 0.0 || width <= 0 || height <= 0) {
        return false;
    }
    const double h = static_cast<double>(height);
    const double w = static_cast<double>(width);
    const bool in_envelope = w <= kParenMaxWidthDeg * spacing &&
                             h >= kParenMinHeightDeg * spacing && h <= kParenMaxHeightDeg * spacing;
    // 窄高的 "1" 也落在这个包络里（da_shi 视频字体：w=0.345 spacing、h=0.86 spacing），
    // 但它的竖笔列墨迹高度≈字形高；括号的弧线单列最多 0.75–0.88 倍字高。
    const bool no_vertical_stem = static_cast<double>(max_column_ink) < kParenMaxColumnInkRatio * h;
    return in_envelope && no_vertical_stem;
}

// 闷音 X 比品数更宽更高（实测约 0.85x0.90 弦距；P/V 通用固定带）。
bool is_mute_candidate(int width, int height, int area, double spacing, double min_area) {
    if (spacing <= 0.0 || width <= 0 || height <= 0) {
        return false;
    }
    const double width_deg = static_cast<double>(width) / spacing;
    const double height_deg = static_cast<double>(height) / spacing;
    return width_deg >= 0.55 && width_deg <= 1.45 && height_deg >= 0.65 && height_deg <= 1.55 &&
           static_cast<double>(width) <= 1.8 * height &&
           static_cast<double>(height) <= 1.8 * width && static_cast<double>(area) >= min_area;
}

} // namespace aiaomr::measure::detail
