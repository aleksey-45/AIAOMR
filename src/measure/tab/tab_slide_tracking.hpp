#pragma once

// TAB 滑音斜线沿墨迹追踪（内部）：Hough 在 10–20° 浅斜线上只报出靠近一端的一小段，
// 这里沿原斜率的窄带把线段补到真实墨迹端点，再做数字关联/两侧块检查。
// 坐标：TAB 带内像素（y 相对 band_top）；长度单位 spacing（弦距）。

#include <cstdint>
#include <vector>

namespace aiaomr::measure::detail {

// 沿线段回采墨迹折线时，在预测 y 上下搜索的半宽（弦距）。
inline constexpr double kInkTrackHalfWidthDeg = 0.18;
// 沿斜率追踪截断斜线的最大延伸（弦距）：night 3—6 连音滑线从 Hough 端点续到对侧数字
// 实测 1.95 弦距；2.5 弦距覆盖且到弦距边界即停。
inline constexpr double kSlideContinuationMaxDeg = 2.5;

// 斜线段（x1<=x2；y 为 TAB 带内行号）。
struct TabSlideSegment {
    int x1{0};
    int y1{0};
    int x2{0};
    int y2{0};
};

TabSlideSegment extend_tab_slide_along_ink(const std::vector<std::uint8_t>& ink_mask, int width,
                                           int height, const TabSlideSegment& segment,
                                           double spacing, double hough_gap_deg);

} // namespace aiaomr::measure::detail
