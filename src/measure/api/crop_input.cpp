#include "internal.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aiaomr::measure::detail {

// 坐标帧：staff_input/tab_input 返回图的原点是各自 local_box 左上角；单行符号/TAB evidence
// 在对应子图帧，audit 再按其 local_box 偏移换到 crop.image 帧。缺子图时按 local_box 现裁。
// A4：页面 x 由 skeleton::staff_page_x/tab_page_x 单源重建（与 review 共用）；本文件只选图。
const common::Image& staff_input(const skeleton::MeasureInput& crop, common::Image& scratch) {
    if (!crop.staff_image.empty()) {
        return crop.staff_image;
    }
    if (!crop.staff_local_box.empty()) {
        scratch = common::crop_region(crop.image, crop.staff_local_box);
        return scratch;
    }
    return crop.image;
}

const common::Image& tab_input(const skeleton::MeasureInput& crop, common::Image& scratch) {
    if (!crop.tab_image.empty()) {
        return crop.tab_image;
    }
    if (!crop.tab_local_box.empty()) {
        scratch = common::crop_region(crop.image, crop.tab_local_box);
        return scratch;
    }
    return crop.image;
}

const common::Image& row_input(const skeleton::MeasureInput& crop, const skeleton::MeasureRow& row,
                               std::size_t row_index, common::Image& scratch) {
    // 多行系统的单行图：row_images[row_index] 是窗口里 owned RowCrop 的清洗行裁片（已去除
    // 其它行/共享墨迹），原点 = row.box，与 row.local_box 同帧；有图时必须优先，否则从整格
    // 图按 local_box 现裁会把外来行墨迹读回来。只有缺图（keep=false 且无 owned crop）时才
    // 回退现裁。返回图原点 = row.local_box 左上角；调用方换算回 crop.image 时加
    // row.local_box.x/y。
    if (row_index < crop.row_images.size() && !crop.row_images[row_index].empty()) {
        return crop.row_images[row_index];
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
