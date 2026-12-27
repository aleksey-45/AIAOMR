#pragma once

// P0-13/P0-14/T16 共用：多行系统行是否可读、目标 staff 行选择、单行子裁片构造与帧换算。
// 窗口化后像素只在窗口的 skeleton::MeasureCropImages 里（rows 与 MeasureCrop.rows 同下标）；
// 行可用性只看 rows[].local_box（行图可以缺失，缺图时按 local_box 从父图现裁）；owned RowCrop
// 清洗行图在 images.rows[row_index]，有图时必须优先（不读回外来行墨迹）。legacy 单 staff+TAB
// 的 rows[] 为空，走旧路径。
//
// T16 帧契约（T15 确认）：
//   - 目标符号 = 目标 staff 子图帧（legacy 单行=staff_input；多行=目标行图的 row-local 帧）；
//     每行 StaffRowSymbols.symbols 在各自行图的 row-local 帧；
//   - rests 目标链在 crop.image 帧（多行目标行读完后平移回 crop 帧）；
//   - TAB 仍在 tab_input（目标 TAB 行）帧；audit symbols_frame=目标 staff 帧、rests=crop 帧。

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "../internal.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// 行数据是否可用于读取：只需 local_box（行图在 rows 同下标的 row_images 里，可为空，缺图按
// local_box 从父图现裁）。
inline bool row_payload_available(const skeleton::MeasureRow& row) {
    return !row.local_box.empty();
}

// 参与 staff 符号/休止逐行读取的 staff 行：至少 2 条线且局部框可用。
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

// 跨小节补检的轻量输入：元数据投影 + 指向窗口/scratch 的 staff 帧图（不拷贝整图）。
struct FrameCrop {
    skeleton::MeasureInput crop;
    const common::Image* image{nullptr};
};

// staff 阶段轻量投影（内存）：只复制 staff 读取路径实际消费的字段与图，不复制 tab_image/
// slide_margin_*/tab_local_box/time_*/multi_rest_count。rows 原样保留（read_staff_cells/
// read_measure_rows 按 rows.empty() 选 legacy/多行，且只遍历 is_symbol_staff_row 的行）。
// 多行：只拷可读 staff 行的行图（images.rows 同下标；缺行图时复制整格图供 local_box 现裁）；
// legacy 单行：按 staff_input 口径预裁为 staff_image（staff_image → staff_local_box 现裁 →
// image），缺 staff_local_box 时保留整格 image 供 score_split_no_blank 的 band 兜底。
inline skeleton::MeasureInput staff_crop_input(const skeleton::MeasureCrop& crop,
                                               const skeleton::MeasureCropImages& images) {
    skeleton::MeasureInput input;
    input.index = crop.index;
    input.deg = crop.deg;
    input.staff_lines = crop.staff_lines;
    input.tab_lines = crop.tab_lines;
    input.glyph_exclusions = crop.glyph_exclusions;
    input.rows = crop.rows;
    if (!crop.rows.empty()) {
        // row_images 与 rows 同下标对齐：只填可读 staff 行需要的图，其余留空。
        input.row_images.resize(crop.rows.size());
        bool need_parent_image = false;
        for (std::size_t index = 0; index < crop.rows.size(); ++index) {
            if (!is_symbol_staff_row(crop.rows[index])) {
                continue;
            }
            if (index < images.rows.size() && !images.rows[index].empty()) {
                input.row_images[index] = images.rows[index];
            } else {
                need_parent_image = true;
            }
        }
        if (need_parent_image) {
            input.image = images.image;
        }
        return input;
    }
    if (!images.staff_image.empty()) {
        input.staff_image = images.staff_image;
    } else if (!crop.staff_local_box.empty()) {
        input.staff_image = common::crop_region(images.image, crop.staff_local_box);
    } else {
        input.image = images.image;
    }
    return input;
}

// 跨小节补检的 staff 帧（cells 目标行）：staff_image → staff_local_box 现裁 → image 三态，
// 与旧 cross_frame_input 同口径；返回窗口/scratch 图引用，不深拷整份 staff 图。
inline FrameCrop cross_frame_input(const skeleton::MeasureCrop& crop,
                                   const skeleton::MeasureCropImages& images,
                                   common::Image& scratch) {
    FrameCrop out;
    out.crop.index = crop.index;
    out.crop.deg = crop.deg;
    out.crop.staff_lines = crop.staff_lines;
    if (!images.staff_image.empty()) {
        out.image = &images.staff_image;
    } else if (!crop.staff_local_box.empty()) {
        scratch = common::crop_region(images.image, crop.staff_local_box);
        out.image = &scratch;
    } else {
        out.image = &images.image;
    }
    return out;
}

// 跨小节行子裁片（row_cells）：元数据/线位/排除区 + 行图引用（row_images[row_index] 优先；
// 缺图按 local_box 从窗口整格图现裁到 scratch）；不深拷整行。行图为 row-local 帧，与
// read_staff_symbol_row 同口径。
inline FrameCrop make_row_subcrop(const skeleton::MeasureCrop& crop,
                                  const skeleton::MeasureCropImages& images,
                                  const skeleton::MeasureRow& row, std::size_t row_index,
                                  common::Image& scratch) {
    FrameCrop out;
    skeleton::MeasureInput& sub = out.crop;
    sub.index = crop.index;
    sub.deg = crop.deg;
    sub.box = row.box;
    sub.staff_lines = row.lines;
    const int dx = row.local_box.empty() ? 0 : row.local_box.x;
    const int dy = row.local_box.empty() ? 0 : row.local_box.y;
    for (const common::Rect& exclusion : crop.glyph_exclusions) {
        sub.glyph_exclusions.push_back(
            common::Rect{exclusion.x - dx, exclusion.y - dy, exclusion.width, exclusion.height});
    }
    if (row_index < images.rows.size() && !images.rows[row_index].empty()) {
        out.image = &images.rows[row_index];
    } else {
        scratch = common::crop_region(images.image, row.local_box);
        out.image = &scratch;
    }
    return out;
}

// T16 阶段级目标校验（read_staff_cells/read_measure_cells/read_measure_rows 入口）：目标选择
// 失败或目标行 track/staff 与 meta 不一致 → 返回 Error（不猜、不回退合并）。只读 meta 的目标
// 字段 + 窗口 crops；legacy rows 空跳过（窗口可起于曲中，不依赖整曲 measures）。
inline std::optional<common::Error>
validate_target_rows(const skeleton::ScoreMeta& meta, const skeleton::MeasureCropWindow& window) {
    for (const skeleton::MeasureCrop& crop : window.measures) {
        const auto target = target_staff_row_index(crop.rows);
        if (!target) {
            return target.error();
        }
        if (target.value() < 0) {
            continue;
        }
        const skeleton::MeasureRow& row = crop.rows[static_cast<std::size_t>(target.value())];
        if (meta.target_track.has_value() && row.track != *meta.target_track) {
            return common::make_error(common::ErrorCode::kMeasureFailed,
                                      "measure target: row track '" + row.track +
                                          "' != meta.target_track '" + *meta.target_track + "'");
        }
        if (meta.target_staff.has_value() && row.staff != *meta.target_staff) {
            return common::make_error(common::ErrorCode::kMeasureFailed,
                                      "measure target: row staff " + std::to_string(row.staff) +
                                          " != meta.target_staff " +
                                          std::to_string(*meta.target_staff));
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
