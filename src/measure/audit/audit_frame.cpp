#include "internal.hpp"

#include <optional>
#include <vector>

#include "../internal/row_frame.hpp"

namespace aiaomr::measure::detail {
namespace {

using common::Rect;

// 行线并入 crop.image 坐标：有 rows 时按 rows[].local_box.y 平移并收集全部同类行
// （多行 staff/tab 都要进 hard mask）；否则 fallback 到 *_lines 加对应 local_box.y。
std::vector<float> lines_in_crop(const skeleton::MeasureInput& crop,
                                 const std::vector<float>& direct, skeleton::RowKind wanted,
                                 const std::optional<Rect>& local_box) {
    std::vector<float> lines;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (row.kind != wanted || row.lines.empty()) {
            continue;
        }
        const int offset = row.local_box.empty() ? 0 : row.local_box.y;
        for (const float line : row.lines) {
            lines.push_back(line + static_cast<float>(offset));
        }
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

CropFrame resolve_crop_frame(const skeleton::MeasureInput& crop) {
    const std::optional<Rect> staff_local =
        crop.staff_local_box.empty() ? std::nullopt : std::optional<Rect>(crop.staff_local_box);
    const std::optional<Rect> tab_local =
        crop.tab_local_box.empty() ? std::nullopt : std::optional<Rect>(crop.tab_local_box);
    CropFrame frame;
    frame.staff_lines =
        lines_in_crop(crop, crop.staff_lines, skeleton::RowKind::kStaff, staff_local);
    frame.tab_lines = lines_in_crop(crop, crop.tab_lines, skeleton::RowKind::kTab, tab_local);
    frame.multi_staff_row = count_symbol_staff_rows(crop) > 1;
    // 单 staff 行：符号读自 staff_input（staff_image 或 staff_local_box 现裁），在 staff 子图帧；
    // 多行（>1 staff 行）：逐行读后已按 local_box 换算回 crop.image 帧，不能再加偏移。
    if (!frame.multi_staff_row && staff_local.has_value()) {
        frame.symbols_frame = MeasureFrame::kStaffFrame;
        frame.symbols_offset_x = staff_local->x;
        frame.symbols_offset_y = staff_local->y;
    } else {
        frame.symbols_frame = MeasureFrame::kCropImage;
    }
    // rests 直接读 crop.image；多行合并时逐行框已加 local_box 换算回 crop.image。
    frame.rests_frame = MeasureFrame::kCropImage;
    // TAB evidence 在 tab_input（tab_image 或 tab_local_box 裁片）帧。
    frame.tab_offset_x = tab_local.has_value() ? tab_local->x : 0;
    frame.tab_offset_y = tab_local.has_value() ? tab_local->y : 0;
    return frame;
}

} // namespace aiaomr::measure::detail
