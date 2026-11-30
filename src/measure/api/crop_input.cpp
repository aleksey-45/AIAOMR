#include "internal.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aiaomr::measure::detail {

const common::Image& staff_input(const skeleton::MeasureCrop& crop, common::Image& scratch) {
    if (!crop.staff_image.empty()) {
        return crop.staff_image;
    }
    if (!crop.staff_local_box.empty()) {
        scratch = common::crop_region(crop.image, crop.staff_local_box);
        return scratch;
    }
    return crop.image;
}

const common::Image& tab_input(const skeleton::MeasureCrop& crop, common::Image& scratch) {
    if (!crop.tab_image.empty()) {
        return crop.tab_image;
    }
    if (!crop.tab_local_box.empty()) {
        scratch = common::crop_region(crop.image, crop.tab_local_box);
        return scratch;
    }
    return crop.image;
}

const common::Image& row_input(const skeleton::MeasureCrop& crop, const skeleton::MeasureRow& row,
                               common::Image& scratch) {
    if (!row.image.empty()) {
        return row.image;
    }
    scratch = common::crop_region(crop.image, row.local_box);
    return scratch;
}

common::Image extended_slide_image(const common::Image& image, const common::Image& left,
                                   const common::Image& right, int* left_width) {
    *left_width = left.empty() ? 0 : left.width;
    const int right_width = right.empty() ? 0 : right.width;
    if (*left_width <= 0 && right_width <= 0) {
        return {};
    }
    common::Image extended;
    extended.width = image.width + *left_width + right_width;
    extended.height = image.height;
    extended.channels = image.channels;
    extended.pixels.assign(static_cast<std::size_t>(extended.width) *
                               static_cast<std::size_t>(extended.height) *
                               static_cast<std::size_t>(extended.channels),
                           255);
    const auto row_bytes = [](const common::Image& img) {
        return static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.channels);
    };
    const std::size_t out_stride = row_bytes(extended);
    const std::size_t img_stride = row_bytes(image);
    const std::size_t left_stride = left.empty() ? 0 : row_bytes(left);
    const std::size_t right_stride = right.empty() ? 0 : row_bytes(right);
    for (int y = 0; y < image.height; ++y) {
        uint8_t* dst = extended.pixels.data() + static_cast<std::size_t>(y) * out_stride;
        if (!left.empty() && y < left.height) {
            std::memcpy(dst, left.pixels.data() + static_cast<std::size_t>(y) * left_stride,
                        left_stride);
        }
        std::memcpy(dst + static_cast<std::size_t>(*left_width) * image.channels,
                    image.pixels.data() + static_cast<std::size_t>(y) * img_stride, img_stride);
        if (!right.empty() && y < right.height) {
            std::memcpy(
                dst + (static_cast<std::size_t>(*left_width) + image.width) * image.channels,
                right.pixels.data() + static_cast<std::size_t>(y) * right_stride, right_stride);
        }
    }
    return extended;
}

} // namespace aiaomr::measure::detail
