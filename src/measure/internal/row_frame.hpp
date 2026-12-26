#pragma once

// P0-13/P0-14/T16 共用：多行系统行是否可读、目标 staff 行选择、单行子裁片构造与帧换算。
// 行可用性只看 rows[].local_box / row.image：keep_crop_sub_images=false 时 T15 仍为多行
// 填 row.image（T14 RowCrop 清洗后行图）；legacy 单 staff+TAB 的 rows[] 为空，走旧路径。
//
// T16 帧契约（T15 确认）：
//   - 目标符号 = 目标 staff 子图帧（legacy 单行=staff_input；多行=目标 row image 的
//     row-local 帧）；每行 StaffRowSymbols.symbols 在各自行图的 row-local 帧；
//   - rests 目标链在 crop.image 帧（多行目标行读完后平移回 crop 帧）；
//   - TAB 仍在 tab_input（目标 TAB 行）帧；audit symbols_frame=目标 staff 帧、rests=crop 帧。

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "../internal.hpp"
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

// T16 目标 staff 行选择（crop.rows 下标）：
//   - rows 为空（legacy 单 staff+TAB）→ -1，调用方走旧 staff_input 路径；
//   - rows 非空只看可读 staff 行：恰 1 个 → 目标（兼容手工 crop）；>1 个必须恰一个
//     row.target；0 个 target → target_row_missing；>1 个 target → target_row_ambiguous；
//     没有可读 staff 行 → 报错。声明了 target 但该行不可读（缺线/缺图）同样报错，不回退到
//     另一条可读行（否则会静默读错轨）。不猜、不合并。
inline common::Result<int> target_staff_row_index(const std::vector<skeleton::MeasureRow>& rows) {
    if (rows.empty()) {
        return -1;
    }
    int sole = -1;
    int first_target = -1;
    int staff_count = 0;
    int target_count = 0;
    int declared_target_count = 0; // 声明为目标的 staff 行数（不论是否可读）
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const skeleton::MeasureRow& row = rows[index];
        if (row.kind != skeleton::RowKind::kStaff) {
            continue;
        }
        if (row.target) {
            ++declared_target_count;
        }
        if (!is_symbol_staff_row(row)) {
            continue;
        }
        ++staff_count;
        sole = static_cast<int>(index);
        if (row.target) {
            ++target_count;
            if (first_target < 0) {
                first_target = static_cast<int>(index);
            }
        }
    }
    if (staff_count == 0) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: no readable staff row in crop rows");
    }
    if (target_count > 1) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: multiple target staff rows");
    }
    if (target_count == 1) {
        return first_target;
    }
    if (declared_target_count > 0) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: declared target staff row is not readable");
    }
    if (staff_count == 1) {
        return sole;
    }
    return common::make_error(common::ErrorCode::kMeasureFailed,
                              "measure/staff: multiple staff rows but no target row");
}

inline common::Result<int> target_staff_row_index(const skeleton::MeasureInput& crop) {
    return target_staff_row_index(crop.rows);
}

// 单行（row-local）子裁片：image 优先 row.image，缺图时按 local_box 从 crop.image 现裁；
// staff_lines=row.lines；glyph_exclusions 从 crop.image 帧平移到行图帧。返回的 sub 走单行
// reader（staff_input→sub.image；不读 rows）。空图由 reader 报错。
inline skeleton::MeasureInput make_row_subcrop(const skeleton::MeasureInput& crop,
                                               const skeleton::MeasureRow& row,
                                               common::Image& scratch) {
    skeleton::MeasureInput sub;
    sub.index = crop.index;
    sub.deg = crop.deg;
    sub.box = row.box;
    const common::Image& row_image = row_input(crop, row, scratch);
    if (!row_image.empty()) {
        sub.image = row_image;
    }
    sub.staff_lines = row.lines;
    const int dx = row.local_box.empty() ? 0 : row.local_box.x;
    const int dy = row.local_box.empty() ? 0 : row.local_box.y;
    for (const common::Rect& exclusion : crop.glyph_exclusions) {
        sub.glyph_exclusions.push_back(
            common::Rect{exclusion.x - dx, exclusion.y - dy, exclusion.width, exclusion.height});
    }
    return sub;
}

// staff 阶段轻量投影（内存）：只复制 staff 读取路径实际消费的字段与图，不复制 tab_image/
// slide_margin_*/tab_local_box/time_*/multi_rest_count。rows 原样保留（read_staff_cells/
// read_measure_rows 按 rows.empty() 选 legacy/多行，且只遍历 is_symbol_staff_row 的行）。
// 多行：仅当可读 staff 行缺 row.image（需按 row.local_box 从父图现裁）时才复制 image；
// legacy 单行：按 staff_input 口径预裁为 staff_image（staff_image → staff_local_box 现裁 →
// image），缺 staff_local_box 时保留整格 image 供 score_split_no_blank 的 band 兜底。
inline skeleton::MeasureInput staff_crop_input(const skeleton::MeasureCrop& crop) {
    skeleton::MeasureInput input;
    input.index = crop.index;
    input.deg = crop.deg;
    input.staff_lines = crop.staff_lines;
    input.tab_lines = crop.tab_lines;
    input.glyph_exclusions = crop.glyph_exclusions;
    input.rows = crop.rows;
    if (!crop.rows.empty()) {
        bool need_parent_image = false;
        for (const skeleton::MeasureRow& row : crop.rows) {
            if (is_symbol_staff_row(row) && row.image.empty()) {
                need_parent_image = true;
                break;
            }
        }
        if (need_parent_image) {
            input.image = crop.image;
        }
        return input;
    }
    if (!crop.staff_image.empty()) {
        input.staff_image = crop.staff_image;
    } else if (!crop.staff_local_box.empty()) {
        input.staff_image = common::crop_region(crop.image, crop.staff_local_box);
    } else {
        input.image = crop.image;
    }
    return input;
}

// 跨小节行子裁片父投影：make_row_subcrop 只读 index/deg/glyph_exclusions 与 row.image
// 缺图时的 parent.image；行图本身由 row 自带，不再为每格保留整份 MeasureInput。
inline skeleton::MeasureInput row_subcrop_parent(const skeleton::MeasureCrop& crop,
                                                 const skeleton::MeasureRow& row) {
    skeleton::MeasureInput parent;
    parent.index = crop.index;
    parent.deg = crop.deg;
    parent.glyph_exclusions = crop.glyph_exclusions;
    if (row.image.empty()) {
        parent.image = crop.image;
    }
    return parent;
}

// T16 阶段级目标校验（read_staff_cells/read_measure_cells 入口）：目标选择失败或目标行
// track 与 meta.target_track 不一致 → 返回 Error（不猜、不回退合并）。legacy rows 空跳过。
inline std::optional<common::Error> validate_target_rows(const skeleton::SkeletonResult& skeleton) {
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto target = target_staff_row_index(crop.rows);
        if (!target) {
            return target.error();
        }
        if (target.value() < 0) {
            continue;
        }
        const skeleton::MeasureRow& row = crop.rows[static_cast<std::size_t>(target.value())];
        if (skeleton.meta.target_track.has_value() && row.track != *skeleton.meta.target_track) {
            return common::make_error(common::ErrorCode::kMeasureFailed,
                                      "measure target: row track '" + row.track +
                                          "' != meta.target_track '" + *skeleton.meta.target_track +
                                          "'");
        }
        if (skeleton.meta.target_staff.has_value() && row.staff != *skeleton.meta.target_staff) {
            return common::make_error(common::ErrorCode::kMeasureFailed,
                                      "measure target: row staff " + std::to_string(row.staff) +
                                          " != meta.target_staff " +
                                          std::to_string(*skeleton.meta.target_staff));
        }
    }
    return std::nullopt;
}

// legacy 单 staff+TAB（rows 空）：目标行元数据由 ScoreMeta 合成（目标轨=bass、-12、meta
// clef/key 初值）；T23 前 key 只作初值透传。
inline StaffRowSymbols legacy_row_meta(const skeleton::ScoreMeta& meta, int index) {
    StaffRowSymbols row;
    row.index = index;
    row.target = true;
    row.track = meta.target_track.value_or(std::string{});
    row.instrument = common::Instrument::kBass;
    row.transpose_semitones = common::default_transpose_semitones(common::Instrument::kBass);
    row.clef = meta.clef;
    if (meta.key.has_value()) {
        row.key_fifths = meta.key->fifths;
        row.key_explicit = true;
    }
    return row;
}

// 多行 MeasureRow → StaffRowSymbols 元数据（符号/rests 由调用方填）。
inline StaffRowSymbols row_meta(const skeleton::MeasureRow& row, int index) {
    StaffRowSymbols entry;
    entry.index = index;
    entry.row_index = row.row_index;
    entry.staff = row.staff;
    entry.track = row.track;
    entry.instrument = row.instrument;
    entry.transpose_semitones = row.transpose_semitones;
    entry.clef = row.clef;
    entry.key_fifths = row.key_fifths;
    entry.key_explicit = row.key_explicit;
    entry.target = row.target;
    return entry;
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
    // 临时记号也要换帧：read_rests 的 accidental_glyph 门拿 crop 帧的 rest 框去比 accidentals，
    // 不同步会让「休止符/临时记号重叠」门在带偏移的路径上失效。
    for (Accidental& accidental : symbols.accidentals) {
        accidental.box.x += dx;
        accidental.box.y += dy;
        accidental.center_x += static_cast<float>(dx);
        accidental.center_y += static_cast<float>(dy);
    }
}

} // namespace aiaomr::measure::detail
