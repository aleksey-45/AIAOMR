#pragma once

// 跨层测试共享的 common::Image 画布小工具；只依赖 common public API。
#include <cstdint>
#include <cstddef>

#include "aiaomr/common/api.hpp"

namespace aiaomr::test_support {

inline common::Image blank_rgb(int width, int height, uint8_t value = 255) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        value);
    return image;
}

// 任意通道数的纯色画布；默认 3 通道白底（== blank_rgb）。
inline common::Image make_image(int width, int height, int channels = 3, uint8_t value = 255) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = channels;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
                            static_cast<std::size_t>(channels),
                        value);
    return image;
}

inline common::Image white_image(int width, int height) {
    return blank_rgb(width, height);
}

inline void fill_rect(common::Image& image, const common::Rect& rect, uint8_t value) {
    const common::Rect clipped =
        common::intersect(rect, common::Rect{0, 0, image.width, image.height});
    for (int y = clipped.y; y < clipped.y1(); ++y) {
        for (int x = clipped.x; x < clipped.x1(); ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = value;
            pixel[1] = value;
            pixel[2] = value;
        }
    }
}

inline void paint_line(common::Image& image, int y, uint8_t value = 30, int thickness = 2) {
    fill_rect(image, common::Rect{0, y, image.width, thickness}, value);
}

}  // namespace aiaomr::test_support
