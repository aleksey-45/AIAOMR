#pragma once

// measure 测试用合成裁片工厂：直接构造 common::Image + skeleton::MeasureCrop，
// 不引入外部图片 fixture（与 purify/skeleton 的 tests/synthetic 同思路）。
// M3a 只画五线/TAB 弦线；M3b 起可画 TAB 品数数字、括号 tie、滑弦斜线（真实谱里弦线在
// 数字/滑弦处断开，工厂也按同样方式断线，保证数字是独立连通域）。

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../tab_glyphs.hpp"

namespace aiaomr::measure::test {

// 一个品数记号：string 用 GP5 弦号（1=最低音弦），x 为块中心（裁片坐标）。
struct FretSpec {
    int string{1};
    int x{80};
    int fret{0};
    bool tied{false};  // 画成 `(fret)`（连音/幽灵音，不重新弹）
};

// 一条滑弦斜线（`/`），应被 tab_digits 按"同弦中位高"规则剔除。
struct SlideSpec {
    int string{1};
    int x{140};
};

struct CropSpec {
    int width{320};            // 裁片宽（px）
    int height{200};           // 裁片高（px）
    float deg{18.0f};          // 谱线间距（px），写进 crop.deg / context.deg
    int staff_lines{5};        // 五线谱线数
    int strings{4};            // TAB 弦数
    int staff_top{12};         // 首根五线 y（裁片坐标）
    int staff_gap_px{18};      // 五线间距（px）
    int tab_top_gap_px{26};    // 五线末线到 TAB 首线的距离（px）
    int tab_gap_px{18};        // TAB 弦间距（px）
    int index{1};              // 显示格 index（1 起）
    bool draw_placeholder_glyphs{false};  // 兼容 M3a 字段：true 时按 frets 画
    std::vector<FretSpec> frets;   // M3b：品数记号（弦线会在记号处断开）
    std::vector<SlideSpec> slides;  // M3b：滑弦斜线
};

inline common::Image make_rgb(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    return image;
}

inline void fill_rect(common::Image& image, int x, int y, int w, int h, uint8_t value) {
    for (int row = std::max(0, y); row < std::min(image.height, y + h); ++row) {
        uint8_t* pixels = image.row(row);
        for (int col = std::max(0, x); col < std::min(image.width, x + w); ++col) {
            pixels[col * 3] = value;
            pixels[col * 3 + 1] = value;
            pixels[col * 3 + 2] = value;
        }
    }
}

// 单像素（不做抗锯齿：分类器判据本来就按二值中点切分）。
inline void set_dark(common::Image& image, int x, int y, uint8_t value = 0) {
    if (x < 0 || x >= image.width || y < 0 || y >= image.height) {
        return;
    }
    uint8_t* pixel = image.pixel(x, y);
    pixel[0] = value;
    pixel[1] = value;
    pixel[2] = value;
}

// TAB 弦线在 (left,right) 区间内断开的像素数（真实谱：数字/滑弦记号周围留白）。
inline void erase_line_run(common::Image& image, int row, int left, int right) {
    if (row < 0 || row >= image.height) {
        return;
    }
    for (int x = std::max(0, left); x < std::min(image.width, right); ++x) {
        set_dark(image, x, row, 255);
    }
}

inline int tab_line_of(const CropSpec& spec, int string) {
    const int tab_top = spec.staff_top + std::max(1, spec.staff_lines - 1) * spec.staff_gap_px +
                        spec.tab_top_gap_px;
    const int tab_index = spec.strings - std::clamp(string, 1, spec.strings);
    return tab_top + tab_index * spec.tab_gap_px;
}

inline int digit_height_px(const CropSpec& spec) {
    return std::max(4, static_cast<int>(std::lround(0.78 * spec.tab_gap_px)));
}

inline int digit_width_px(int height) {
    return std::max(1, (16 * height + 12) / 24);
}

// 括号：窄而高的弧（宽约 0.22 弦距、高约 0.95 弦距），与真实 `(3)` 形状同量级。
inline void draw_paren(common::Image& image, int center_x, int center_y, int height,
                       bool opening) {
    const int width = std::max(3, static_cast<int>(std::lround(height * 0.28)));
    const int half = width / 2;
    for (int y = 0; y < height; ++y) {
        const double t = height <= 1 ? 0.0 : static_cast<double>(y) / (height - 1);
        const int offset = static_cast<int>(
            std::lround(half * (1.0 - std::sin(3.14159265358979323846 * t))));
        const int x = opening ? center_x - half + offset : center_x + half - offset;
        set_dark(image, x, center_y - height / 2 + y);
        set_dark(image, x + (opening ? 1 : -1), center_y - height / 2 + y);
    }
}

// 画 `fret` 数字串（最近邻放大旧模板）；返回总宽。
inline int draw_digits(common::Image& image, int left, int top, int height, const std::string& text,
                       int gap) {
    int x = left;
    for (const char ch : text) {
        detail::draw_digit_glyph(image, x, top, height, ch - '0', 0);
        x += digit_width_px(height) + gap;
    }
    return x - left - gap;
}

// 滑弦斜线：一条横跨弦线的短斜线（高约 0.5 弦距、宽约 0.55 弦距）。
inline void draw_slide_mark(common::Image& image, int center_x, int center_y, int width,
                            int height) {
    const int steps = std::max(1, std::max(width, height));
    for (int step = 0; step <= steps; ++step) {
        const int x = center_x - width / 2 + step * width / steps;
        const int y = center_y + height / 2 - step * height / steps;
        set_dark(image, x, y);
        set_dark(image, x, y + 1);
    }
}

// 把 spec.frets / spec.slides 画到裁片上：先断弦线，再画字形/斜线。
inline void draw_tab_marks(common::Image& image, const CropSpec& spec) {
    const int height = digit_height_px(spec);
    const int glyph_gap = std::max(1, static_cast<int>(std::lround(0.08 * spec.tab_gap_px)));
    for (const FretSpec& fret : spec.frets) {
        const int line_y = tab_line_of(spec, fret.string);
        const std::string text = std::to_string(fret.fret);
        int width = static_cast<int>(text.size()) * digit_width_px(height) +
                    (static_cast<int>(text.size()) - 1) * glyph_gap;
        int extra = 0;
        if (fret.tied) {
            extra = std::max(3, static_cast<int>(std::lround(height * 0.28))) + glyph_gap;
        }
        const int total = width + 2 * extra;
        const int left = fret.x - total / 2;
        erase_line_run(image, line_y, left - 2, left + total + 2);
        int cursor = left;
        if (fret.tied) {
            draw_paren(image, cursor + extra / 2, line_y, std::max(10, (height * 6) / 5), true);
            cursor += extra;
        }
        draw_digits(image, cursor, line_y - height / 2, height, text, glyph_gap);
        cursor += width;
        if (fret.tied) {
            draw_paren(image, cursor + extra / 2, line_y, std::max(10, (height * 6) / 5), false);
        }
    }
    for (const SlideSpec& slide : spec.slides) {
        const int line_y = tab_line_of(spec, slide.string);
        const int width = std::max(4, static_cast<int>(std::lround(0.55 * spec.tab_gap_px)));
        const int slide_height = std::max(4, static_cast<int>(std::lround(0.50 * spec.tab_gap_px)));
        erase_line_run(image, line_y, slide.x - width / 2 - 2, slide.x + width / 2 + 3);
        draw_slide_mark(image, slide.x, line_y, width, slide_height);
    }
}

// 合成一个可读裁片：白底 + 五线 + TAB 弦线（+ 可选品数/滑弦记号）；线位相对裁片左上角。
inline skeleton::MeasureCrop make_measure_crop(const CropSpec& spec) {
    skeleton::MeasureCrop crop;
    crop.index = spec.index;
    crop.page = 0;
    crop.system = 1;
    crop.deg = spec.deg;
    crop.multi_rest_count = 1;
    crop.image = make_rgb(spec.width, spec.height);

    const int line_left = std::max(2, spec.width / 24);
    const int line_width = std::max(2, spec.width - 2 * line_left);
    for (int line = 0; line < spec.staff_lines; ++line) {
        const int y = spec.staff_top + line * spec.staff_gap_px;
        fill_rect(crop.image, line_left, y, line_width, 1, 0);
        crop.staff_lines.push_back(static_cast<float>(y));
    }
    const int tab_top = spec.staff_top + std::max(1, spec.staff_lines - 1) * spec.staff_gap_px +
                        spec.tab_top_gap_px;
    for (int line = 0; line < spec.strings; ++line) {
        const int y = tab_top + line * spec.tab_gap_px;
        fill_rect(crop.image, line_left, y, line_width, 1, 0);
        crop.tab_lines.push_back(static_cast<float>(y));
    }
    if (!spec.frets.empty() || !spec.slides.empty()) {
        draw_tab_marks(crop.image, spec);
    }
    crop.box = common::Rect{0, 0, spec.width, spec.height};
    return crop;
}

inline MeasureContext make_context(const CropSpec& spec) {
    MeasureContext context;
    context.strings = spec.strings;
    context.ticks_per_beat = 480;   // GP5 标准 resolution
    context.beats_per_measure = 4;  // 4/4
    context.video_scale = false;
    context.deg = spec.deg;
    return context;
}

// 多显示格裁片：index 递增，其余参数相同。
inline std::vector<skeleton::MeasureCrop> make_measure_crops(int count, const CropSpec& base) {
    std::vector<skeleton::MeasureCrop> crops;
    crops.reserve(static_cast<std::size_t>(std::max(0, count)));
    for (int index = 0; index < count; ++index) {
        CropSpec spec = base;
        spec.index = index + 1;
        crops.push_back(make_measure_crop(spec));
    }
    return crops;
}

// 把一组合法裁片读成 MeasureResult（M3b：evidence 记 TAB 数字块，beats 仍空）。
// 同时按输入契约只拷贝小节图/相对线位到 frames（导出用，不带页面/全局字段）。
inline MeasureFrame make_frame(const skeleton::MeasureCrop& crop, int index) {
    MeasureFrame frame;
    frame.index = index;
    frame.image = crop.image;
    frame.staff_lines = crop.staff_lines;
    frame.tab_lines = crop.tab_lines;
    frame.deg = crop.deg;
    return frame;
}

inline MeasureResult read_all(const std::vector<skeleton::MeasureCrop>& crops,
                              const ReadOptions& options = ReadOptions{}) {
    MeasureResult result;
    result.measures.reserve(crops.size());
    result.frames.reserve(crops.size());
    for (const skeleton::MeasureCrop& crop : crops) {
        MeasureContext context;
        context.strings = static_cast<int>(crop.tab_lines.size());
        context.ticks_per_beat = 480;
        context.beats_per_measure = 4;
        context.video_scale = false;
        context.deg = crop.deg;
        const auto data = read_measure(crop, context, options);
        if (data.ok()) {
            result.frames.push_back(make_frame(crop, data.value().index));
            result.measures.push_back(data.value());
        }
    }
    return result;
}

}  // namespace aiaomr::measure::test
