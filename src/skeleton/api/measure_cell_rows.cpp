#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// 单格裁片的行级切分：staff+TAB 旧路径按整行无墨分隔，多行系统（如 staff+staff）按行间留白
// 切行，再按每行 header/签名切线左移；最后补兼容字段、子裁片与 M-79 slide 邻域像素。
// 由 measure_cell.cpp 的 build_measure_cell 在裁出整格后调用。

namespace aiaomr::skeleton::detail {
namespace {

// 兼容旧路径：staff/TAB 之间找整行无墨分隔；单 staff+tab 行为不变。
void fill_legacy_pair_rows(const CellContext& ctx, const std::vector<int>& signature_row_cut,
                           const common::Rect& box, SkeletonResult& result, MeasureCrop& measure) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const double cut = ctx.cut;
    for (const float y : system.staff_lines) {
        measure.staff_lines.push_back(y - static_cast<float>(box.y));
    }
    const int split = find_blank_split(gray, box, system.staff_lines, system.tab_lines, cut);
    if (split > box.y && split < box.y1() - 1) {
        common::Rect staff_box{box.x, box.y, box.width, split - box.y};
        // header 兜底/系统内签名只切 staff 行：TAB 行（TAB 字样/首音数字）保持原样。
        int first_staff_row = -1;
        for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index) {
            if (system.rows[row_index].kind == RowKind::kStaff &&
                system.rows[row_index].lines.size() >= 2) {
                first_staff_row = static_cast<int>(row_index);
                break;
            }
        }
        if (first_staff_row >= 0) {
            const int header_row_cut =
                static_cast<std::size_t>(first_staff_row) < ctx.header_cut.row_cut_x.size()
                    ? ctx.header_cut.row_cut_x[static_cast<std::size_t>(first_staff_row)]
                    : 0;
            const int cut_x = std::max(
                header_row_cut, signature_row_cut[static_cast<std::size_t>(first_staff_row)]);
            if (cut_x > staff_box.x && cut_x < staff_box.x1()) {
                staff_box.width -= cut_x - staff_box.x;
                staff_box.x = cut_x;
            }
        }
        measure.tab_box = common::Rect{box.x, split + 1, box.width, box.y1() - (split + 1)};
        // staff_image 起点可能因 header/签名切线右移；local box 必须反映这个偏移，
        // measure 层按 staff_local_box 从 measure.image 现裁时才对得上。
        measure.staff_local_box =
            common::Rect{staff_box.x - box.x, 0, staff_box.width, split - box.y};
        measure.tab_local_box =
            common::Rect{0, split + 1 - box.y, box.width, box.y1() - (split + 1)};
        if (ctx.keep_sub_images) {
            measure.staff_image = crop_image(ctx.page_image, staff_box);
            measure.tab_image = crop_image(ctx.page_image, measure.tab_box);
        }
        for (const float y : system.tab_lines) {
            measure.tab_lines.push_back(y - static_cast<float>(measure.tab_box.y));
        }
        return;
    }
    add_warning(result, "score_split_no_blank", "no ink-free row between staff and TAB", box);
    for (const float y : system.tab_lines) {
        measure.tab_lines.push_back(y - static_cast<float>(box.y));
    }
}

// 多行系统（如 staff+staff）：按行间留白切行裁片；无留白退到中线。
void fill_multi_row_crops(const CellContext& ctx, const std::vector<int>& signature_row_cut,
                          const common::Rect& box, MeasureCrop& measure) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const double cut = ctx.cut;
    std::vector<common::Rect> row_boxes;
    row_boxes.reserve(system.rows.size());
    int row_top = box.y;
    for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index) {
        int row_bottom = box.y1();
        if (row_index + 1 < system.rows.size()) {
            const std::vector<float>& lines = system.rows[row_index].lines;
            const std::vector<float>& next_lines = system.rows[row_index + 1].lines;
            int split = find_blank_split(gray, box, lines, next_lines, cut);
            if (split <= row_top || split >= box.y1() - 1) {
                split = static_cast<int>(std::lround((lines.back() + next_lines.front()) / 2.0));
                split = std::clamp(split, row_top + 1, box.y1() - 2);
            }
            row_bottom = split;
        }
        row_boxes.push_back(
            common::Rect{box.x, row_top, box.width, std::max(1, row_bottom - row_top)});
        row_top = row_bottom;
    }
    // 多 staff 行：按每行自己的 header 切线/系统内签名切线左移该行裁片（行间可以不对齐）。
    for (std::size_t row_index = 0; row_index < row_boxes.size(); ++row_index) {
        if (system.rows[row_index].kind != RowKind::kStaff) {
            continue;
        }
        const int header_cut_x =
            row_index < ctx.header_cut.row_cut_x.size() ? ctx.header_cut.row_cut_x[row_index] : 0;
        const int cut_x = std::max(header_cut_x, signature_row_cut[row_index]);
        if (cut_x <= 0) {
            continue;
        }
        common::Rect& row_box = row_boxes[row_index];
        if (cut_x > row_box.x && cut_x < row_box.x1()) {
            row_box.width = row_box.x1() - cut_x;
            row_box.x = cut_x;
        }
    }
    for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index) {
        const SystemRow& system_row = system.rows[row_index];
        MeasureRow row;
        row.kind = system_row.kind;
        row.box = row_boxes[row_index];
        row.local_box =
            common::Rect{row.box.x - box.x, row.box.y - box.y, row.box.width, row.box.height};
        if (ctx.keep_sub_images) {
            row.image = crop_image(ctx.page_image, row.box);
        }
        row.lines.reserve(system_row.lines.size());
        for (const float y : system_row.lines) {
            row.lines.push_back(y - static_cast<float>(row.box.y));
        }
        measure.rows.push_back(std::move(row));
    }
    // 兼容字段：首个 staff/tab 行；多 staff 行由下游按 rows 逐行读。
    // box 始终填（measure 据此在 keep_crop_sub_images=false 时现裁），子图按开关决定。
    bool have_staff = false;
    bool have_tab = false;
    for (const MeasureRow& row : measure.rows) {
        if (row.kind == RowKind::kStaff && !have_staff) {
            have_staff = true;
            if (ctx.keep_sub_images) {
                measure.staff_image = row.image;
            }
            measure.staff_local_box = row.local_box;
            measure.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && !have_tab) {
            have_tab = true;
            if (ctx.keep_sub_images) {
                measure.tab_image = row.image;
            }
            measure.tab_box = row.box;
            measure.tab_local_box = row.local_box;
            measure.tab_lines = row.lines;
        }
    }
    if (!have_staff && !measure.rows.empty()) {
        if (ctx.keep_sub_images) {
            measure.staff_image = measure.image;
        }
        measure.staff_local_box = common::Rect{0, 0, box.width, box.height};
        measure.staff_lines = system.staff_lines;
        for (float& y : measure.staff_lines) {
            y -= static_cast<float>(box.y);
        }
    }
}

// M-79：给 measure 的 slide 检测准备左右各 0.5×TAB spacing 的邻域像素（仅滑线检测用）。
void attach_slide_margins(const CellContext& ctx, MeasureCrop& measure) {
    if (measure.tab_lines.empty() || measure.tab_box.width <= 0) {
        return;
    }
    std::vector<double> gaps;
    for (std::size_t i = 1; i < measure.tab_lines.size(); ++i) {
        gaps.push_back(static_cast<double>(measure.tab_lines[i] - measure.tab_lines[i - 1]));
    }
    std::sort(gaps.begin(), gaps.end());
    const double spacing = gaps.empty() ? 0.0 : gaps[gaps.size() / 2];
    const int margin = static_cast<int>(std::lround(0.5 * spacing));
    if (margin <= 0) {
        return;
    }
    const int left_x = measure.tab_box.x - margin;
    if (left_x >= 0) {
        measure.slide_margin_left =
            crop_image(ctx.page_image,
                       common::Rect{left_x, measure.tab_box.y, margin, measure.tab_box.height});
    }
    const int right_x = measure.tab_box.x1();
    const int right_w = std::min(margin, ctx.page_image.width - right_x);
    if (right_w > 0) {
        measure.slide_margin_right =
            crop_image(ctx.page_image,
                       common::Rect{right_x, measure.tab_box.y, right_w, measure.tab_box.height});
    }
}

} // namespace

void fill_measure_rows(const CellContext& ctx, const std::vector<int>& signature_row_cut,
                       const common::Rect& box, SkeletonResult& result, MeasureCrop& measure) {
    const SystemCore& system = ctx.system;
    const bool legacy_pair = system.rows.size() == 2 && system.rows[0].kind == RowKind::kStaff &&
                             system.rows[1].kind == RowKind::kTab;
    if (legacy_pair) {
        fill_legacy_pair_rows(ctx, signature_row_cut, box, result, measure);
    } else {
        fill_multi_row_crops(ctx, signature_row_cut, box, measure);
    }
    attach_slide_margins(ctx, measure);
}

} // namespace aiaomr::skeleton::detail
