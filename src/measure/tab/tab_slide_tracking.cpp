#include "tab_slide_tracking.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace aiaomr::measure::detail {

// 沿斜线方向追踪实际墨迹，把 Hough 截短的线段补到真实端点：10–20° 的连音滑线（3—6）
// 常被弦线/数字切断，Hough 只报出靠近一端的一小段，会被误判成单侧斜线。追踪只沿原斜率
// 的窄带找连续墨迹（允许 hough_gap 的短断口），补完后重新做数字关联/两侧块检查。
TabSlideSegment extend_tab_slide_along_ink(const std::vector<std::uint8_t>& ink_mask, int width,
                                           int height, const TabSlideSegment& segment,
                                           double spacing, double hough_gap_deg) {
    TabSlideSegment result = segment;
    const int dx = segment.x2 - segment.x1;
    const int dy = segment.y2 - segment.y1;
    if (dx <= 0) {
        return result;
    }
    const double slope = static_cast<double>(dy) / static_cast<double>(dx);
    const int radius = std::max(1, static_cast<int>(std::lround(kInkTrackHalfWidthDeg * spacing)));
    const int max_extra =
        std::max(1, static_cast<int>(std::lround(kSlideContinuationMaxDeg * spacing)));
    const int max_gap = std::max(1, static_cast<int>(std::lround(hough_gap_deg * spacing)));
    const auto track = [&](int start_x, int start_y, int direction) {
        int last_x = start_x;
        int last_y = start_y;
        int gap = 0;
        for (int step = 1; step <= max_extra; ++step) {
            const int x = start_x + direction * step;
            if (x < 0 || x >= width) {
                break;
            }
            const int center = static_cast<int>(std::lround(
                static_cast<double>(start_y) + slope * static_cast<double>(x - start_x)));
            int sum = 0;
            int count = 0;
            for (int offset = -radius; offset <= radius; ++offset) {
                const int y = center + offset;
                if (y < 0 || y >= height) {
                    continue;
                }
                if (ink_mask[static_cast<std::size_t>(y) * width + x] == 0) {
                    continue;
                }
                sum += y;
                ++count;
            }
            if (count > 0) {
                last_x = x;
                last_y = sum / count;
                gap = 0;
            } else if (++gap > max_gap) {
                break;
            }
        }
        return std::pair<int, int>{last_x, last_y};
    };
    const auto right = track(segment.x2, segment.y2, 1);
    const auto left = track(segment.x1, segment.y1, -1);
    result.x2 = right.first;
    result.y2 = right.second;
    result.x1 = left.first;
    result.y1 = left.second;
    return result;
}

} // namespace aiaomr::measure::detail
