#include "scroll_region.hpp"

#include <algorithm>

namespace aiaomr::purify::detail {

common::Rect scroll_content_rect(const common::Image& image, const Mask& mask) {
    const common::Rect full{0, 0, image.width, image.height};
    if (image.width <= 0 || image.height <= 0 || mask.empty()) {
        return full;
    }
    const double scale_x = static_cast<double>(mask.width) / image.width;
    const double scale_y = static_cast<double>(mask.height) / image.height;
    int top = 0;
    int bottom = image.height;
    int left = 0;
    int right = image.width;
    const auto row_masked = [&](int y) {
        const int mask_y = std::clamp(static_cast<int>(y * scale_y), 0, mask.height - 1);
        int marked = 0;
        for (int x = 0; x < mask.width; ++x) {
            if (mask.at(x, mask_y) != 0) {
                ++marked;
            }
        }
        return static_cast<double>(marked) / mask.width;
    };
    const auto col_masked = [&](int x) {
        const int mask_x = std::clamp(static_cast<int>(x * scale_x), 0, mask.width - 1);
        int marked = 0;
        for (int y = 0; y < mask.height; ++y) {
            if (mask.at(mask_x, y) != 0) {
                ++marked;
            }
        }
        return static_cast<double>(marked) / mask.height;
    };
    while (top < bottom && row_masked(top) > 0.5) {
        ++top;
    }
    while (bottom > top && row_masked(bottom - 1) > 0.5) {
        --bottom;
    }
    while (left < right && col_masked(left) > 0.5) {
        ++left;
    }
    while (right > left && col_masked(right - 1) > 0.5) {
        --right;
    }
    if (right - left < 8 || bottom - top < 8) {
        return full;
    }
    return common::Rect{left, top, right - left, bottom - top};
}

}  // namespace aiaomr::purify::detail
