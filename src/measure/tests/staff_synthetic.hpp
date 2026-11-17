#pragma once

// measure 节奏测试用合成五线谱字形：在 synthetic_page.hpp 的裁片上画符头/符干/符尾/横梁/
// 休止/附点/连音弧。只画黑墨迹（0）在 3 通道 RGB 上，不用字体/外部图片。
// 尺寸一律以 deg（谱线间距）为单位，与检测判据同一口径；位置参数用裁片像素。

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "synthetic_page.hpp"

namespace aiaomr::measure::test {

inline void put_pixel(common::Image& image, int x, int y, uint8_t value) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
        return;
    }
    uint8_t* pixel = image.pixel(x, y);
    pixel[0] = value;
    pixel[1] = value;
    pixel[2] = value;
}

inline int px(const CropSpec& spec, double deg_value) {
    return static_cast<int>(std::lround(deg_value * static_cast<double>(spec.deg)));
}

// 旋转角 0 的椭圆（实心）：用于画实心符头 / 实心椭圆块。
inline void fill_ellipse(common::Image& image, double centre_x, double centre_y, double radius_x,
                         double radius_y, uint8_t value = 0) {
    const int x0 = static_cast<int>(std::floor(centre_x - radius_x)) - 1;
    const int x1 = static_cast<int>(std::ceil(centre_x + radius_x)) + 1;
    const int y0 = static_cast<int>(std::floor(centre_y - radius_y)) - 1;
    const int y1 = static_cast<int>(std::ceil(centre_y + radius_y)) + 1;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const double dx = (static_cast<double>(x) - centre_x) / std::max(radius_x, 1e-6);
            const double dy = (static_cast<double>(y) - centre_y) / std::max(radius_y, 1e-6);
            if (dx * dx + dy * dy <= 1.0) {
                put_pixel(image, x, y, value);
            }
        }
    }
}

inline void fill_rect_px(common::Image& image, int x, int y, int width, int height,
                         uint8_t value = 0) {
    fill_rect(image, x, y, width, height, value);
}

// 有宽度的直线段（Bresenham + 方形笔刷），用于符干/符尾/斜线。
inline void draw_stroke(common::Image& image, double x0, double y0, double x1, double y1,
                        int thickness, uint8_t value = 0) {
    const int steps =
        std::max(1, static_cast<int>(std::ceil(std::max(std::abs(x1 - x0), std::abs(y1 - y0)))));
    const int half = std::max(0, thickness / 2);
    for (int step = 0; step <= steps; ++step) {
        const double t = static_cast<double>(step) / static_cast<double>(steps);
        const int x = static_cast<int>(std::lround(x0 + (x1 - x0) * t));
        const int y = static_cast<int>(std::lround(y0 + (y1 - y0) * t));
        for (int dy = -half; dy <= half; ++dy) {
            for (int dx = -half; dx <= half; ++dx) {
                put_pixel(image, x + dx, y + dy, value);
            }
        }
    }
}

// 实心符头：宽 1.15 格、高 0.78 格（旧 head_templates 实心模板口径）。
inline void draw_filled_head(common::Image& image, const CropSpec& spec, int centre_x,
                             int centre_y) {
    fill_ellipse(image, centre_x, centre_y, 1.15 * spec.deg / 2.0, 0.78 * spec.deg / 2.0, 0);
}

// 空心符头：whole 宽 1.64 高 0.98（宽扁环），half 宽 1.26 高 0.88（透镜孔）。
inline void draw_hollow_head(common::Image& image, const CropSpec& spec, int centre_x,
                             int centre_y, bool whole) {
    const double outer_x = (whole ? 1.64 : 1.26) * spec.deg / 2.0;
    const double outer_y = (whole ? 0.98 : 0.88) * spec.deg / 2.0;
    // 孔尺寸按旧版 gallery 实测：whole 0.72x0.76 格、minim 1.02x0.46 格（透镜孔）。
    const double inner_x = (whole ? 0.72 : 1.02) * spec.deg / 2.0;
    const double inner_y = (whole ? 0.76 : 0.46) * spec.deg / 2.0;
    const int x0 = static_cast<int>(std::floor(centre_x - outer_x)) - 1;
    const int x1 = static_cast<int>(std::ceil(centre_x + outer_x)) + 1;
    const int y0 = static_cast<int>(std::floor(centre_y - outer_y)) - 1;
    const int y1 = static_cast<int>(std::ceil(centre_y + outer_y)) + 1;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const double dx = (static_cast<double>(x) - centre_x) / std::max(outer_x, 1e-6);
            const double dy = (static_cast<double>(y) - centre_y) / std::max(outer_y, 1e-6);
            const double ix = (static_cast<double>(x) - centre_x) / std::max(inner_x, 1e-6);
            const double iy = (static_cast<double>(y) - centre_y) / std::max(inner_y, 1e-6);
            if (dx * dx + dy * dy <= 1.0 && ix * ix + iy * iy > 1.0) {
                put_pixel(image, x, y, 0);
            }
        }
    }
}

// 符干：厚度 0.12 格；符干在符头左缘（down，符头在上）或右缘（up，符头在下）。
inline int draw_stem(common::Image& image, const CropSpec& spec, int head_centre_x,
                     int head_centre_y, bool stem_up) {
    const int thickness = std::max(1, px(spec, 0.12));
    const int offset = px(spec, 0.58);
    const int stem_x = stem_up ? head_centre_x + offset : head_centre_x - offset;
    const int length = px(spec, 3.2);
    const int top = stem_up ? head_centre_y - length : head_centre_y;
    const int bottom = stem_up ? head_centre_y : head_centre_y + length;
    fill_rect_px(image, stem_x - thickness / 2, top, thickness, bottom - top + 1, 0);
    return stem_x;
}

// 符尾钩：从符干自由端向右上弯的弧线；hooks=1..3 画叠起来的 1..3 条平行弧。
inline void draw_flags(common::Image& image, const CropSpec& spec, int stem_x, int free_y,
                       bool stem_up, int hooks) {
    // 1 px 细笔画：横梁检测的"去符干"会把它当细笔画抹掉，不会伪装成横梁层。
    const int thickness = 1;
    const int direction = stem_up ? -1 : 1;   // 符尾朝符干一侧（up 在下方，down 在上方）
    for (int hook = 0; hook < hooks; ++hook) {
        const double base = static_cast<double>(free_y) -
                            static_cast<double>(direction) * px(spec, 0.28 * hook);
        const double width = px(spec, 1.15);
        const double height = px(spec, 1.25);
        const int steps = std::max(4, static_cast<int>(width));
        for (int step = 0; step < steps; ++step) {
            const double t = static_cast<double>(step) / static_cast<double>(steps - 1);
            const double x = static_cast<double>(stem_x) + width * t;
            const double y = base - static_cast<double>(direction) * height * std::pow(t, 1.4);
            draw_stroke(image, x, y, x + 1.0, y - static_cast<double>(direction) * 1.0,
                        thickness, 0);
        }
    }
}

// 横梁：两端自由端之间的粗斜线；thickness 0.22 格。
inline void draw_beam(common::Image& image, const CropSpec& spec, int x0, int y0, int x1, int y1) {
    const int thickness = std::max(2, px(spec, 0.22));
    draw_stroke(image, x0, y0, x1, y1, thickness, 0);
}

// 一对同高符头 + 连音弧；same_pitch 为真时两符头同高（tie），否则错开（slur）。
inline void draw_tie_arc(common::Image& image, const CropSpec& spec, int x0, int x1, int head_y,
                         bool above) {
    const int thickness = std::max(1, px(spec, 0.09));
    const int steps = std::max(6, x1 - x0);
    const double base = static_cast<double>(head_y) - static_cast<double>(px(spec, 0.55)) *
                                                           (above ? 1.0 : -1.0);
    for (int step = 0; step <= steps; ++step) {
        const double t = static_cast<double>(step) / static_cast<double>(steps);
        const double x = static_cast<double>(x0) + (static_cast<double>(x1) - x0) * t;
        const double arc = 4.0 * t * (1.0 - t) * px(spec, 0.45);
        const double y = base - (above ? 1.0 : -1.0) * arc;
        draw_stroke(image, x, y, x, y, thickness, 0);
    }
}

// 附点：直径 0.32 格的实心圆。
inline void draw_dot(common::Image& image, const CropSpec& spec, int centre_x, int centre_y) {
    fill_ellipse(image, centre_x, centre_y, 0.16 * spec.deg, 0.16 * spec.deg, 0);
}

// 八分休止：左上圆点 + 顶横笔 + 近竖直斜钩；高 1.9 格、宽约 0.8 格。
inline void draw_eighth_rest(common::Image& image, const CropSpec& spec, int centre_x,
                             int centre_y) {
    const int thickness = std::max(1, px(spec, 0.11));
    // 圆点明显凸出主体左缘（>=0.30 格）才会被数成 1 个钩；顶横笔把它与斜钩连成一块。
    fill_ellipse(image, centre_x - px(spec, 0.55), centre_y - px(spec, 0.70), px(spec, 0.16),
                 px(spec, 0.16), 0);
    draw_stroke(image, centre_x - px(spec, 0.55), centre_y - px(spec, 0.70),
                centre_x + px(spec, 0.30), centre_y - px(spec, 0.78), thickness, 0);
    draw_stroke(image, centre_x + px(spec, 0.30), centre_y - px(spec, 0.78),
                centre_x - px(spec, 0.30), centre_y + px(spec, 0.92), thickness, 0);
}

// 四分休止：竖长波浪折线（高 2.6 格、宽约 0.5 格）；被谱线切开后碎片 x 重叠足够合并。
inline void draw_quarter_rest(common::Image& image, const CropSpec& spec, int centre_x,
                              int centre_y) {
    const int thickness = std::max(1, px(spec, 0.13));
    const int half_height = px(spec, 1.30);
    const int amplitude = px(spec, 0.20);
    const double periods = 2.5;
    const int steps = 48;
    double previous_x = static_cast<double>(centre_x);
    double previous_y = static_cast<double>(centre_y - half_height);
    for (int step = 1; step <= steps; ++step) {
        const double t = static_cast<double>(step) / static_cast<double>(steps);
        const double x = static_cast<double>(centre_x) +
                         amplitude * std::sin(2.0 * std::acos(-1.0) * periods * t);
        const double y = static_cast<double>(centre_y - half_height) +
                         2.0 * half_height * t;
        draw_stroke(image, previous_x, previous_y, x, y, thickness, 0);
        previous_x = x;
        previous_y = y;
    }
}

// 矩形休止：宽 0.90 格、高 0.42 格（>= 0.15/0.35 的判据带内）。
inline void draw_rect_rest(common::Image& image, const CropSpec& spec, int left, int top) {
    fill_rect_px(image, left, top, px(spec, 0.90), std::max(2, px(spec, 0.42)), 0);
}

}  // namespace aiaomr::measure::test
