#include "tab_digits.hpp"

#include <algorithm>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {
namespace {

// 括号判据：数字块几何 P/V 共用；括号成像 P（扫描）较宽高、V（视频）较窄，
// 暂按 video_scale 选成像包络，待 shape-based（弧长/端点）括号模型后合并。
constexpr double kParenMinHeightDeg = 0.85;
constexpr double kParenMaxHeightDeg = 1.60;
constexpr double kParenMaxWidthDeg = 0.35;
constexpr double kVideoParenMinHeightDeg = 0.80;
constexpr double kVideoParenMaxHeightDeg = 1.45;
constexpr double kVideoParenMaxWidthDeg = 0.32;

}  // namespace

bool is_paren_shaped(int width, int height, double spacing, bool video_scale,
                     const MeasureThresholds& thresholds) {
    (void)thresholds;
    if (spacing <= 0.0 || width <= 0 || height <= 0) {
        return false;
    }
    const double h = static_cast<double>(height);
    const double w = static_cast<double>(width);
    const double min_h = video_scale ? kVideoParenMinHeightDeg : kParenMinHeightDeg;
    const double max_w = video_scale ? kVideoParenMaxWidthDeg : kParenMaxWidthDeg;
    const double max_h = video_scale ? kVideoParenMaxHeightDeg : kParenMaxHeightDeg;
    return w <= max_w * spacing && h >= min_h * spacing && h <= max_h * spacing;
}

// 闷音 X 比品数更宽更高（实测约 0.85x0.90 弦距；P/V 通用固定带）。
bool is_mute_candidate(int width, int height, int area, double spacing, double min_area) {
    if (spacing <= 0.0 || width <= 0 || height <= 0) {
        return false;
    }
    const double width_deg = static_cast<double>(width) / spacing;
    const double height_deg = static_cast<double>(height) / spacing;
    return width_deg >= 0.55 && width_deg <= 1.45 && height_deg >= 0.65 &&
           height_deg <= 1.55 && static_cast<double>(width) <= 1.8 * height &&
           static_cast<double>(height) <= 1.8 * width &&
           static_cast<double>(area) >= min_area;
}

}  // namespace aiaomr::measure::detail
