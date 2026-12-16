#pragma once

// P0-13/P0-14 共用：多行系统行是否可读、staff 行计数，以及单行符号的帧换算。
// keep_crop_sub_images=false 时 skeleton 只填 rows[].local_box、row.image 为空；行读取必须
// 以 local_box（或已有 row.image）为准，不能以 row.image 非空作为“多行”门槛。
// 多行合并门槛与 writers/review 的 count_staff_rows>1 坐标帧约定一致：
//   - >1 个可读 staff 行：逐行读取后换算回 crop.image 帧；
//   - 单 staff 行：staff 符号在 staff_input 子图帧，rests 直接读 crop.image 帧。

#include <cstddef>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// 行数据是否可用于读取：keep=true 用 row.image，keep=false 按 local_box 从 crop.image 现裁。
inline bool row_payload_available(const skeleton::MeasureRow& row) {
    return !row.local_box.empty() || !row.image.empty();
}

// 参与 staff 符号/休止逐行读取的 staff 行：至少 2 条线且行图/局部框可用。
inline bool is_symbol_staff_row(const skeleton::MeasureRow& row) {
    return row.kind == skeleton::RowKind::kStaff && row.lines.size() >= 2 &&
           row_payload_available(row);
}

inline int count_symbol_staff_rows(const skeleton::MeasureInput& crop) {
    int count = 0;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (is_symbol_staff_row(row)) {
            ++count;
        }
    }
    return count;
}

// 单行 staff 符号（staff 子图帧）→ crop.image 帧：read_rests 的重叠否决/模板擦除读的是
// crop.image，必须先把符号框换到同一帧（只平移 rests/template 用到的几何）。
inline void shift_symbols_to_crop(StaffSymbols& symbols, int dx, int dy) {
    for (NoteHead& head : symbols.noteheads) {
        head.box.x += dx;
        head.box.y += dy;
        head.cx += static_cast<float>(dx);
        head.cy += static_cast<float>(dy);
    }
    for (Stem& stem : symbols.stems) {
        stem.box.x += dx;
        stem.box.y += dy;
        stem.x += static_cast<float>(dx);
        stem.y_top += static_cast<float>(dy);
        stem.y_bottom += static_cast<float>(dy);
    }
    for (BeamMark& beam : symbols.beams) {
        for (common::PointF& point : beam.quad) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
    }
}

} // namespace aiaomr::measure::detail
