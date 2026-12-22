#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

// 找非空白墨迹边界（行/列暗像素数 > 2），外扩 margin；全白返回空矩形。
common::Rect ink_bounds(const common::Image& image, int margin) {
    if (image.empty()) {
        return common::Rect{};
    }
    std::vector<int> row_ink(static_cast<std::size_t>(image.height), 0);
    std::vector<int> col_ink(static_cast<std::size_t>(image.width), 0);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        if (image.channels == 3) {
            // luma_rgb(p, 3) < 210 等价于加权和 < 210000；省去逐像素整数除法。
            for (int x = 0; x < image.width; ++x) {
                const uint8_t* pixel = row + static_cast<std::size_t>(x) * 3;
                if (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114 < 210000) {
                    ++row_ink[static_cast<std::size_t>(y)];
                    ++col_ink[static_cast<std::size_t>(x)];
                }
            }
            continue;
        }
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            if (common::luma_rgb(pixel, image.channels) < 210) {
                ++row_ink[static_cast<std::size_t>(y)];
                ++col_ink[static_cast<std::size_t>(x)];
            }
        }
    }
    int top = -1;
    int bottom = -1;
    int left = -1;
    int right = -1;
    for (int y = 0; y < image.height; ++y) {
        if (row_ink[static_cast<std::size_t>(y)] > 2) {
            if (top < 0) {
                top = y;
            }
            bottom = y;
        }
    }
    for (int x = 0; x < image.width; ++x) {
        if (col_ink[static_cast<std::size_t>(x)] > 2) {
            if (left < 0) {
                left = x;
            }
            right = x;
        }
    }
    if (top < 0 || left < 0) {
        return common::Rect{};
    }
    top = std::max(0, top - margin);
    bottom = std::min(image.height - 1, bottom + margin);
    left = std::max(0, left - margin);
    right = std::min(image.width - 1, right + margin);
    return common::Rect{left, top, right - left + 1, bottom - top + 1};
}

} // namespace aiaomr::purify::detail
