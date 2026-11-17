#pragma once

// measure 测试用合成裁片工厂：直接构造 common::Image + skeleton::MeasureCrop，
// 不引入外部图片 fixture（与 purify/skeleton 的 tests/synthetic 同思路）。
// M3a 只画五线/TAB 弦线；TAB 数字与符头字形留给 M3b 在 draw_placeholder_glyphs 里扩展。

#include <algorithm>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure::test {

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
    bool draw_placeholder_glyphs{false};  // M3b：画数字/符头；M3a 空实现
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

// 数字/符头占位：M3b 在这里落真实字形（弦号/品位/时值输入）；M3a 保持空实现，
// 不画任何会被误读成检测结果的东西。
inline void draw_placeholder_glyphs(common::Image& /*image*/, const CropSpec& /*spec*/) {}

// 合成一个可读裁片：白底 + 五线 + TAB 弦线；线位与 image 一致（相对裁片左上角）。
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
    if (spec.draw_placeholder_glyphs) {
        draw_placeholder_glyphs(crop.image, spec);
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

// 把一组合法裁片读成 MeasureResult（M3a 全部 abstain；dump/CLI 测试共用）。
inline MeasureResult read_all(const std::vector<skeleton::MeasureCrop>& crops,
                              const ReadOptions& options = ReadOptions{}) {
    MeasureResult result;
    result.measures.reserve(crops.size());
    for (const skeleton::MeasureCrop& crop : crops) {
        MeasureContext context;
        context.strings = static_cast<int>(crop.tab_lines.size());
        context.ticks_per_beat = 480;
        context.beats_per_measure = 4;
        context.video_scale = false;
        context.deg = crop.deg;
        const auto data = read_measure(crop, context, options);
        if (data.ok()) {
            result.measures.push_back(data.value());
        }
    }
    return result;
}

}  // namespace aiaomr::measure::test
