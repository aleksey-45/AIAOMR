#pragma once

// skeleton 测试共用灰度页/画线助手；只允许 src/skeleton/tests/ 内 include。
#include <cstddef>
#include <cstdint>

#include "../internal/image.hpp"

namespace aiaomr::skeleton::test_support {

inline detail::Gray blank_page(int width, int height, uint8_t paper) {
    detail::Gray gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), paper);
    return gray;
}

inline void plot(detail::Gray& gray, int x, int y, uint8_t ink) {
    if (x < 0 || y < 0 || x >= gray.width || y >= gray.height) {
        return;
    }
    gray.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(gray.width) +
                static_cast<std::size_t>(x)] = ink;
}

inline void plot_row(detail::Gray& gray, int y, int thickness, uint8_t ink) {
    for (int row = y; row < y + thickness && row < gray.height; ++row) {
        for (int x = 0; x < gray.width; ++x) {
            plot(gray, x, row, ink);
        }
    }
}

inline void plot_hline(detail::Gray& gray, int y, int thickness, uint8_t ink) {
    plot_row(gray, y, thickness, ink);
}

}  // namespace aiaomr::skeleton::test_support
