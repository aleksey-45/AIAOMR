#include "internal.hpp"

#include <algorithm>
#include <optional>
#include <vector>

namespace aiaomr::measure::detail {
namespace {

using common::Rect;

// 行线并入 crop.image 坐标：优先 rows[].local_box，其次 *_local_box，最后原值。
std::vector<float> lines_in_crop(const skeleton::MeasureCrop& crop,
                                 const std::vector<float>& direct,
                                 std::vector<skeleton::RowKind> wanted,
                                 const std::optional<Rect>& local_box) {
    std::vector<float> lines;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (std::find(wanted.begin(), wanted.end(), row.kind) == wanted.end()) {
            continue;
        }
        if (row.lines.empty()) {
            continue;
        }
        const int offset = row.local_box.empty() ? 0 : row.local_box.y;
        for (const float line : row.lines) {
            lines.push_back(line + static_cast<float>(offset));
        }
        break;
    }
    if (lines.empty() && !direct.empty()) {
        const int offset = local_box.has_value() && !local_box->empty() ? local_box->y : 0;
        for (const float line : direct) {
            lines.push_back(line + static_cast<float>(offset));
        }
    }
    return lines;
}

} // namespace

CropFrame resolve_crop_frame(const skeleton::MeasureCrop& crop) {
    const std::optional<Rect> staff_local =
        crop.staff_local_box.empty() ? std::nullopt : std::optional<Rect>(crop.staff_local_box);
    const std::optional<Rect> tab_local =
        crop.tab_local_box.empty() ? std::nullopt : std::optional<Rect>(crop.tab_local_box);
    CropFrame frame;
    frame.staff_lines =
        lines_in_crop(crop, crop.staff_lines, {skeleton::RowKind::kStaff}, staff_local);
    frame.tab_lines = lines_in_crop(crop, crop.tab_lines, {skeleton::RowKind::kTab}, tab_local);
    frame.staff_offset_x = staff_local.has_value() ? staff_local->x : 0;
    frame.staff_offset_y = staff_local.has_value() ? staff_local->y : 0;
    frame.tab_offset_x = tab_local.has_value() ? tab_local->x : 0;
    frame.tab_offset_y = tab_local.has_value() ? tab_local->y : 0;
    return frame;
}

} // namespace aiaomr::measure::detail
