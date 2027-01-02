#include "../internal.hpp"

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

} // namespace aiaomr::measure::detail
