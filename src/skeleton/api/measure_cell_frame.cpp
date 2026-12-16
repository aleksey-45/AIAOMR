#include "aiaomr/skeleton/api.hpp"

#include <algorithm>

// A4：MeasureCrop 的显式输入投影与坐标 helper。measure 层不直接读 view-only 字段，
// 相邻对几何与页面 x 统一从这里/公开 helper 取；数值口径见 docs/spec/measure_spec.md §1。

namespace aiaomr::skeleton {
namespace {

// 可读 staff 行：keep_crop_sub_images=false 时 row.image 为空、只有 local_box，不能只看 image。
int readable_staff_rows(const MeasureCrop& crop) {
    int count = 0;
    for (const MeasureRow& row : crop.rows) {
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2 &&
            (!row.local_box.empty() || !row.image.empty())) {
            ++count;
        }
    }
    return count;
}

} // namespace

MeasureInput measure_crop_input(const MeasureCrop& crop) {
    MeasureInput input;
    input.index = crop.index;
    input.box = crop.box;
    input.image = crop.image;
    input.staff_image = crop.staff_image;
    input.tab_image = crop.tab_image;
    input.slide_margin_left = crop.slide_margin_left;
    input.slide_margin_right = crop.slide_margin_right;
    input.staff_local_box = crop.staff_local_box;
    input.tab_local_box = crop.tab_local_box;
    input.deg = crop.deg;
    input.staff_lines = crop.staff_lines;
    input.tab_lines = crop.tab_lines;
    input.rows = crop.rows;
    input.glyph_exclusions = crop.glyph_exclusions;
    input.time_beats = crop.time_beats;
    input.time_beat_type = crop.time_beat_type;
    input.time_source = crop.time_source;
    input.multi_rest_count = crop.multi_rest_count;
    return input;
}

MeasureNeighbor measure_neighbor(const MeasureCrop& left, const MeasureCrop& right) {
    MeasureNeighbor neighbor;
    neighbor.same_system = left.page == right.page && left.system == right.system;
    neighbor.gap_px = right.box.x - left.box.x1();
    neighbor.overlap_px =
        std::min(left.box.y1(), right.box.y1()) - std::max(left.box.y, right.box.y);
    neighbor.min_height_px = std::min(left.box.height, right.box.height);
    return neighbor;
}

StaffFrame staff_frame_offset(const MeasureCrop& crop) {
    if (readable_staff_rows(crop) > 1 || crop.staff_local_box.empty()) {
        return StaffFrame{};
    }
    return StaffFrame{crop.staff_local_box.x, crop.staff_local_box.y};
}

double staff_page_x(const MeasureCrop& crop, double local_x) {
    const StaffFrame frame = staff_frame_offset(crop);
    return static_cast<double>(crop.box.x + frame.x) + local_x;
}

common::Rect tab_page_frame(const MeasureCrop& crop) {
    const int origin_x = crop.tab_local_box.empty() ? 0 : crop.tab_local_box.x;
    const int origin_y = crop.tab_local_box.empty() ? 0 : crop.tab_local_box.y;
    int width = crop.tab_local_box.empty() ? crop.image.width : crop.tab_local_box.width;
    int height = crop.tab_local_box.empty() ? crop.image.height : crop.tab_local_box.height;
    if (!crop.tab_image.empty()) {
        width = crop.tab_image.width;
        height = crop.tab_image.height;
    }
    return common::Rect{crop.box.x + origin_x, crop.box.y + origin_y, width, height};
}

double tab_page_x(const MeasureCrop& crop, double x_ratio) {
    const common::Rect frame = tab_page_frame(crop);
    return static_cast<double>(frame.x) + x_ratio * static_cast<double>(frame.width);
}

} // namespace aiaomr::skeleton
