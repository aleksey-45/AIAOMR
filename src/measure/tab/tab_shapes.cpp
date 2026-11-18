#include "tab_digits.hpp"

#include <algorithm>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {
namespace {

// 括号判据（旧 v0 digit_scan.py::_PAREN_*）；单位：TAB 弦距。
constexpr double kParenMinHeightDeg = 0.85;
constexpr double kParenMaxWidthDeg = 0.35;
constexpr double kParenMaxHeightDeg = 1.60;

}  // namespace

bool is_paren_shaped(int width, int height, double spacing, bool video_scale,
                     const MeasureThresholds& thresholds) {
    if (spacing <= 0.0) {
        return false;
    }
    const double min_height = video_scale ? thresholds.video_scale.paren_min_height_deg
                                          : kParenMinHeightDeg;
    const double max_width = video_scale ? thresholds.video_scale.paren_max_width_deg
                                         : kParenMaxWidthDeg;
    const double max_height = video_scale ? thresholds.video_scale.paren_max_height_deg
                                          : kParenMaxHeightDeg;
    return static_cast<double>(width) <= max_width * spacing &&
           static_cast<double>(height) >= min_height * spacing &&
           static_cast<double>(height) <= max_height * spacing;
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
