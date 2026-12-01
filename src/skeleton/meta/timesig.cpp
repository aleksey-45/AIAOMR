#include "../internal/header.hpp"
#include "../internal/image.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace aiaomr::skeleton::detail {

// V 视频尺度下拍号可能与调号粘成一个字形块、或在字形链里被拆散：在 header 搜索窗内找
// "竖向穿过多条线间空隙"的连续宽墨列（>=4 列），右缘即拍号区域右缘。识别在切 header 之前完成。
int detect_timesig_region_right(const Gray& gray, double cut, int clef_x, double staff_top,
                                double staff_bottom, const std::vector<float>& staff_lines,
                                double window_px, double deg) {
    if (gray.empty() || deg <= 0.0) {
        return -1;
    }
    const int search_end =
        std::min(gray.width, static_cast<int>(std::lround(clef_x + window_px)));
    const int top = static_cast<int>(std::lround(staff_top));
    const int bottom = static_cast<int>(std::lround(staff_bottom));
    const int span_min = std::max(4, static_cast<int>(std::lround((staff_bottom - staff_top) * 0.5)));
    std::vector<int> line_rows;
    line_rows.reserve(staff_lines.size());
    for (const float line_y : staff_lines) {
        line_rows.push_back(static_cast<int>(std::lround(line_y)));
    }
    const auto is_line_row = [&line_rows](int y) {
        for (const int line : line_rows) {
            if (std::abs(y - line) <= 2) {
                return true;
            }
        }
        return false;
    };
    int run = 0;
    int rightmost_run_end = -1;
    for (int x = std::max(0, clef_x); x < search_end; ++x) {
        int dark = 0;
        for (int y = top; y < bottom; ++y) {
            if (!is_line_row(y) && gray.at(x, y) < cut) {
                ++dark;
            }
        }
        if (dark >= span_min) {
            ++run;
            if (run >= 4) {
                rightmost_run_end = x;
            }
        } else {
            run = 0;
        }
    }
    return rightmost_run_end;
}

}  // namespace aiaomr::skeleton::detail
