#pragma once

// system_merge 各测试 TU 共用的 fixture：合成页/系统绘制、帧裁剪、拼接入口与断言小工具。
// 仅测试使用；helper 用 inline 函数放具名测试 namespace（与 src/measure/tests/test_helpers.hpp
// 同一约定），多 TU 包含不会重复定义，也不依赖 anonymous namespace。合成图只服务 purify
// 拼接/切页单元测试，不代表真实语料。

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../stitch/overlap.hpp"
#include "../../stitch/system.hpp"
#include "../../stitch/system_internal.hpp"
#include "../../system/detect.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::test::system_merge {

using aiaomr::common::Image;
using aiaomr::purify::Mask;
using aiaomr::purify::PurifyOptions;
using aiaomr::purify::PurifyWarning;
using aiaomr::purify::StitchDomain;
using aiaomr::purify::detail::detect_system_bands;
using aiaomr::purify::detail::detect_system_bands_by_spacing;
using aiaomr::purify::detail::extract_bands;
using aiaomr::purify::detail::overlap_band_count;
using aiaomr::purify::detail::stitch_systems;
using aiaomr::purify::detail::StitchOutput;
using aiaomr::purify::detail::SystemBand;
using aiaomr::purify::detail::to_gray;

inline constexpr int kWidth = 600;
inline constexpr int kStaffSpacing = 13;
inline constexpr int kTabSpacing = 20;
inline constexpr int kStaffLines = 5;
inline constexpr int kTabLines = 4;

inline Image blank_page(int width, int height) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    return image;
}

inline void paint_dark(Image& image, int x, int y, int width, int height) {
    for (int row = std::max(0, y); row < std::min(image.height, y + height); ++row) {
        for (int col = std::max(0, x); col < std::min(image.width, x + width); ++col) {
            uint8_t* pixel = image.pixel(col, row);
            pixel[0] = 0;
            pixel[1] = 0;
            pixel[2] = 0;
        }
    }
}

inline void paint_line(Image& image, int y) {
    paint_dark(image, 40, y, image.width - 80, 1);
}

// 一条系统：号行数字块 + staff 五线 + TAB 四弦；variant 决定音符/小节线排布，让不同
// 系统的墨迹纹理各不相同（真实谱面里系统内容不同，带级 NCC 才能区分它们）。
inline void paint_system(Image& image, int top, int staff_spacing, int tab_spacing, int variant) {
    constexpr int kNumberHeight = 18;
    const int number_top = top - kNumberHeight - 6;
    for (int digit = 0; digit < 5; ++digit) {
        paint_dark(image, 40 + digit * 100, number_top, 18, kNumberHeight);
    }
    for (int line = 0; line < kStaffLines; ++line) {
        paint_line(image, top + line * staff_spacing);
    }
    const int staff_bottom = top + (kStaffLines - 1) * staff_spacing;
    const int tab_top = staff_bottom + 60;
    for (int line = 0; line < kTabLines; ++line) {
        paint_line(image, tab_top + line * tab_spacing);
    }
    // 符头/符干与 TAB 数字：按 variant 分散，制造只属于这条系统的墨迹纹理。
    for (int note = 0; note < 14; ++note) {
        const int x = 40 + (note * 137 + variant * 211) % 500;
        const int y = top + (note * 7 + variant * 3) % 44;
        paint_dark(image, x, y, 14, 10);
        paint_dark(image, x + 6, y - 14, 2, 14);
    }
    for (int digit = 0; digit < 12; ++digit) {
        const int x = 50 + (digit * 167 + variant * 89) % 520;
        const int y = tab_top + (digit * 11 + variant * 5) % 50;
        paint_dark(image, x, y, 10, 14);
    }
    // 小节线（竖直 2px），位置随 variant 变化。
    for (int bar = 0; bar < 4; ++bar) {
        const int x = 70 + (bar * 127 + variant * 53) % 480;
        paint_dark(image, x, top - 10, 2, staff_bottom - top + 30);
    }
}

// 造测试用“整页”：5 条内容各不相同的系统 + 第 3 条系统被帧底切开。
inline Image make_page_canvas() {
    Image canvas = blank_page(kWidth, 1400);
    const int tops[] = {40, 310, 560, 830, 1110};
    for (int index = 0; index < 5; ++index) {
        paint_system(canvas, tops[index], kStaffSpacing, kTabSpacing, index);
    }
    return canvas;
}

// 从上帧裁出 [y0, y0+height) 行。
inline Image crop_rows(const Image& image, int y0, int height) {
    Image out = blank_page(image.width, height);
    const int copy_height = std::min(height, std::max(0, image.height - y0));
    for (int y = 0; y < copy_height; ++y) {
        const uint8_t* source = image.row(y0 + y);
        std::copy(source, source + image.stride(), out.row(y));
    }
    return out;
}

inline StitchOutput run_stitch(const std::vector<Image>& frames) {
    PurifyOptions options;
    // P2.5 合并在系统识别路径上生效；默认关闭路径输出与 P2 保持逐字节一致。
    options.detect_systems = true;
    // 这些用例测旧顺序路径（P2.5、prepend、相邻去重）；行模式在下面的用例里单独测。
    options.stitch_domain = StitchDomain::kOrderedSequence;
    // 这些用例测旧路径的跨帧打包（preserve=false），页边界新语义见 page-boundary 用例。
    options.preserve_input_pages = false;
    const std::vector<Mask> masks;
    return stitch_systems(frames, masks, options);
}

inline StitchOutput run_stitch_rows(const std::vector<Image>& frames) {
    PurifyOptions options;
    options.detect_systems = true;
    options.stitch_domain = StitchDomain::kVideoRow;
    const std::vector<Mask> masks;
    return stitch_systems(frames, masks, options);
}

// 默认配置（row_mode=true 且不强制）：有序输入应自动回旧顺序路径，乱序才走行模式。
inline StitchOutput run_stitch_domain(const std::vector<Image>& frames, StitchDomain domain) {
    PurifyOptions options;
    options.detect_systems = true;
    options.stitch_domain = domain;
    options.preserve_input_pages = false; // 分派等价用例按旧跨帧打包口径比较
    const std::vector<Mask> masks;
    return stitch_systems(frames, masks, options);
}

inline StitchOutput run_ordered_domain(const std::vector<Image>& frames, bool preserve_input_pages,
                                       int max_side_px = 0) {
    PurifyOptions options;
    options.detect_systems = true;
    options.stitch_domain = StitchDomain::kOrderedSequence;
    options.preserve_input_pages = preserve_input_pages;
    if (max_side_px > 0) {
        options.page_max_side_px = max_side_px;
    }
    const std::vector<Mask> masks;
    return stitch_systems(frames, masks, options);
}

inline int count_warnings(const StitchOutput& out, const std::string& code) {
    return static_cast<int>(
        std::count_if(out.warnings.begin(), out.warnings.end(),
                      [&code](const PurifyWarning& warning) { return warning.code == code; }));
}

inline int dark_pixels(const Image& image, int y0, int y1) {
    int count = 0;
    for (int y = std::max(0, y0); y < std::min(image.height, y1); ++y) {
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = image.pixel(x, y);
            count += (pixel[0] == 0) ? 1 : 0;
        }
    }
    return count;
}

inline std::vector<SystemBand> page_bands(const Image& page) {
    return detect_system_bands(to_gray(page));
}

// 行模式打包页的行间距/块间距与拼接帧不同，用结构判定（按线距）复检行数与行结构。
inline std::vector<SystemBand> page_bands_structured(const Image& page) {
    return detect_system_bands_by_spacing(to_gray(page));
}

} // namespace aiaomr::purify::test::system_merge
