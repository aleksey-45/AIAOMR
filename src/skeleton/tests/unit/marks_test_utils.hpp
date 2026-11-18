#pragma once

// S3 marks/meta 单测共用合成页工厂：只写像素，不引入外部图片 fixture。
// 页尺寸/线距按真实 P 页量级（deg=20px）；字形从内部模板数据渲染，保证与检测器共用同一形状。

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"

#include "../../internal.hpp"
#include "../../system/marks.hpp"

namespace aiaomr::skeleton::test {

inline common::Image make_rgb(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    return image;
}

inline void fill_rect(common::Image& image, int x, int y, int width, int height,
                      uint8_t value = 0) {
    for (int row = std::max(0, y); row < std::min(image.height, y + height); ++row) {
        uint8_t* pixels = image.row(row);
        for (int column = std::max(0, x); column < std::min(image.width, x + width); ++column) {
            pixels[static_cast<std::size_t>(column) * 3] = value;
            pixels[static_cast<std::size_t>(column) * 3 + 1] = value;
            pixels[static_cast<std::size_t>(column) * 3 + 2] = value;
        }
    }
}

// 五线谱 + TAB 4 弦；返回的 SystemCore 与线位一致。
inline detail::SystemCore make_system(int page, int staff_top, int spacing, int staff_x0,
                                      int staff_x1, int tab_gap = 30, int tab_spacing = 24) {
    detail::SystemCore system;
    system.page = page;
    system.deg = static_cast<float>(spacing);
    for (int line = 0; line < 5; ++line) {
        system.staff_lines.push_back(static_cast<float>(staff_top + line * spacing));
    }
    const int tab_top = staff_top + 4 * spacing + tab_gap;
    for (int line = 0; line < 4; ++line) {
        system.tab_lines.push_back(static_cast<float>(tab_top + line * tab_spacing));
    }
    system.top = staff_top - 20;
    system.bottom = tab_top + 3 * tab_spacing + 20;
    (void)staff_x0;
    (void)staff_x1;
    return system;
}

// 画完整的一条谱表+TAB 线（供 make_system 配套使用）。
inline void draw_staves(common::Image& image, const detail::SystemCore& system, int x0, int x1) {
    for (const float y : system.staff_lines) {
        fill_rect(image, x0, static_cast<int>(std::lround(y)), x1 - x0, 2);
    }
    for (const float y : system.tab_lines) {
        fill_rect(image, x0, static_cast<int>(std::lround(y)), x1 - x0, 2);
    }
}

inline void draw_vertical(common::Image& image, int x, int y0, int y1, int thickness) {
    fill_rect(image, x, y0, thickness, y1 - y0);
}

// 低音谱号：实心块（宽 2.3deg、高 3.5deg）+ 右侧两个小圆点（F 谱号特征）。
inline void draw_bass_clef(common::Image& image, int x, int staff_top, int spacing) {
    fill_rect(image, x, staff_top - static_cast<int>(0.25 * spacing),
              static_cast<int>(2.3 * spacing), static_cast<int>(3.5 * spacing));
    const int dot_x = x + static_cast<int>(2.3 * spacing) + 3;
    fill_rect(image, dot_x, staff_top + static_cast<int>(1.3 * spacing), 7, 7);
    fill_rect(image, dot_x, staff_top + static_cast<int>(2.3 * spacing), 7, 7);
}

// 降号：一条 0.25deg 宽的竖笔（检测器按竖笔分类升降号，合成页只需笔画）。
inline void draw_flat(common::Image& image, int x, int staff_top, int spacing) {
    fill_rect(image, x, staff_top + static_cast<int>(0.4 * spacing),
              std::max(3, static_cast<int>(0.25 * spacing)),
              static_cast<int>(2.5 * spacing));
}

// 从内部 16x24 模板渲染一个字形（目标高 target_height px，保持模板宽高比）。
inline int render_template(common::Image& image, const detail::GlyphCanvas& canvas, int x,
                           int y, int target_height) {
    int min_row = canvas.kHeight;
    int max_row = -1;
    int min_col = canvas.kWidth;
    int max_col = -1;
    for (int row = 0; row < canvas.kHeight; ++row) {
        for (int column = 0; column < canvas.kWidth; ++column) {
            if (canvas.values[static_cast<std::size_t>(row) * canvas.kWidth + column] >
                0.30f) {
                min_row = std::min(min_row, row);
                max_row = std::max(max_row, row);
                min_col = std::min(min_col, column);
                max_col = std::max(max_col, column);
            }
        }
    }
    if (max_row < min_row || max_col < min_col) {
        return 0;
    }
    const int shape_height = max_row - min_row + 1;
    const int shape_width = max_col - min_col + 1;
    const double scale = static_cast<double>(target_height) / shape_height;
    const int target_width = std::max(1, static_cast<int>(std::lround(shape_width * scale)));
    for (int py = 0; py < target_height; ++py) {
        const int source_row = min_row + std::min(shape_height - 1,
                                                  static_cast<int>(py / scale));
        for (int px = 0; px < target_width; ++px) {
            const int source_col = min_col + std::min(shape_width - 1,
                                                      static_cast<int>(px / scale));
            if (canvas.values[static_cast<std::size_t>(source_row) * canvas.kWidth +
                              source_col] > 0.30f) {
                fill_rect(image, x + px, y + py, 1, 1);
            }
        }
    }
    return target_width;
}

// 画文本字形（可直接用 digit_templates().text[digit]）。
inline int draw_text_digit(common::Image& image, int digit, int x, int y,
                           int target_height) {
    return render_template(image, detail::digit_templates().text[static_cast<std::size_t>(digit)],
                           x, y, target_height);
}

// 画拍号数字（内部模板只覆盖 2/4；label 给 2 或 4 在 beat_type 模板里）。
inline int draw_beat_type_digit(common::Image& image, int digit, int x, int y,
                                int target_height) {
    const std::size_t index = digit == 2 ? 0 : 1;
    return render_template(image, detail::digit_templates().beat_type[index], x, y,
                           target_height);
}

// 画小写 x（"4x" 的 x）：两条交叉斜线。
inline void draw_x_glyph(common::Image& image, int x, int y, int size) {
    for (int i = 0; i < size; ++i) {
        fill_rect(image, x + i, y + i, 2, 2);
        fill_rect(image, x + (size - 1 - i), y + i, 2, 2);
    }
}

// 反复记号圆点（落在谱表第 2、3 间：staff_top + 1.5deg / 2.5deg）。
inline void draw_repeat_dots(common::Image& image, int x, int staff_top, int spacing) {
    fill_rect(image, x, staff_top + static_cast<int>(std::lround(1.5 * spacing)), 7, 7);
    fill_rect(image, x, staff_top + static_cast<int>(std::lround(2.5 * spacing)), 7, 7);
}

inline detail::Gray to_gray_of(const common::Image& image) {
    return detail::to_gray(image);
}

}  // namespace aiaomr::skeleton::test
