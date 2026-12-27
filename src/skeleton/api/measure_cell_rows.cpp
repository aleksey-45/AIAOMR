#include "internal.hpp"
#include "../system/common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// 单格裁片的行级切分：staff+TAB 旧路径按整行无墨分隔，多行系统（如 staff+staff）按行间留白
// 切行，再按每行 header/签名切线左移；最后补兼容字段、子裁片与 M-79 slide 邻域像素。
// 由 measure_cell.cpp 的 build_measure_cell 在裁出整格后调用。

namespace aiaomr::skeleton::detail {

// TAB 谱号 "TAB" 是竖排三个字母，纵向跨度约 2.5–3 倍 TAB 弦距；正常品数字形高约 1 倍弦距。
// 按列投影找"首格左缘附近、够宽、纵向跨度 >= 2 倍弦距"的列段（小节线很窄会被宽度闸挡掉），
// 返回该列段右缘 + 少量余量的页面 x（0=未检出）。
int tab_clef_cut_x(const Gray& gray, double cut, const common::Rect& box,
                   const std::vector<float>& tab_lines) {
    if (gray.empty() || tab_lines.size() < 2) {
        return 0;
    }
    std::vector<double> gaps;
    gaps.reserve(tab_lines.size() - 1);
    for (std::size_t i = 1; i < tab_lines.size(); ++i) {
        gaps.push_back(static_cast<double>(tab_lines[i]) - static_cast<double>(tab_lines[i - 1]));
    }
    std::sort(gaps.begin(), gaps.end());
    const double spacing = gaps.empty() ? 0.0 : gaps[gaps.size() / 2];
    if (spacing <= 1.0) {
        return 0;
    }
    const int top = std::max(0, static_cast<int>(std::floor(tab_lines.front() - 0.6 * spacing)));
    const int bottom =
        std::min(gray.height, static_cast<int>(std::ceil(tab_lines.back() + 0.6 * spacing)) + 1);
    if (bottom - top < 4) {
        return 0;
    }
    const int x0 = std::clamp(box.x, 0, gray.width);
    const int x1 =
        std::min({gray.width, box.x1(), x0 + static_cast<int>(std::lround(4.0 * spacing))});
    if (x1 - x0 < 4) {
        return 0;
    }
    // 抹掉 TAB 弦线行，避免五线/弦线把竖排字母在列投影上连成一整条。
    const std::vector<LineInkSpan> spans = line_ink_geometry_spans(gray, cut, x0, x1, tab_lines);
    const std::vector<uint8_t> line_rows = line_geometry_rows(gray.height, tab_lines, spans);
    const int columns = x1 - x0;
    std::vector<int> column_top(static_cast<std::size_t>(columns), -1);
    std::vector<int> column_bottom(static_cast<std::size_t>(columns), -1);
    for (int i = 0; i < columns; ++i) {
        const int x = x0 + i;
        for (int y = top; y < bottom; ++y) {
            if (line_rows[static_cast<std::size_t>(y)] != 0) {
                continue;
            }
            if (gray.at(x, y) < cut) {
                if (column_top[static_cast<std::size_t>(i)] < 0) {
                    column_top[static_cast<std::size_t>(i)] = y;
                }
                column_bottom[static_cast<std::size_t>(i)] = y;
            }
        }
    }
    const int min_glyph_width = std::max(3, static_cast<int>(std::lround(0.35 * spacing)));
    const int max_glyph_width =
        std::max(min_glyph_width + 1, static_cast<int>(std::lround(1.6 * spacing)));
    const int near_left_limit = x0 + static_cast<int>(std::lround(2.0 * spacing));
    int run_start = -1;
    for (int i = 0; i <= columns; ++i) {
        const bool inked = i < columns && column_top[static_cast<std::size_t>(i)] >= 0;
        if (inked) {
            if (run_start < 0) {
                run_start = i;
            }
            continue;
        }
        if (run_start < 0) {
            continue;
        }
        const int run_end = i - 1;
        const int width = run_end - run_start + 1;
        int run_top = gray.height;
        int run_bottom = -1;
        for (int j = run_start; j <= run_end; ++j) {
            run_top = std::min(run_top, column_top[static_cast<std::size_t>(j)]);
            run_bottom = std::max(run_bottom, column_bottom[static_cast<std::size_t>(j)]);
        }
        const int extent = run_bottom - run_top + 1;
        const bool candidate = x0 + run_start <= near_left_limit && width >= min_glyph_width &&
                               width <= max_glyph_width &&
                               static_cast<double>(extent) >= 2.0 * spacing;
        if (candidate) {
            const int cut_x = x0 + run_end + 1 + 2;
            if (cut_x > box.x + 1 && cut_x < box.x1()) {
                return cut_x;
            }
        }
        run_start = -1;
    }
    return 0;
}

namespace {

// C：行切线完整性。切线行有墨时，就近吸附到空白行（<=1.5deg），并限制在相邻两条 staff
// 之间；吸附不到就保留原切线并报 crop_boundary_ink，绝不静默把墨迹切在行外。
bool row_has_ink(const Gray& gray, const common::Rect& box, int y, double cut) {
    if (gray.empty() || y < 0 || y >= gray.height) {
        return false;
    }
    const int x0 = std::clamp(box.x, 0, gray.width);
    const int x1 = std::clamp(box.x1(), 0, gray.width);
    for (int x = x0; x < x1; ++x) {
        if (gray.at(x, y) < cut) {
            return true;
        }
    }
    return false;
}

int snap_split_to_blank(const Gray& gray, const common::Rect& box, double cut, double deg,
                        const std::vector<float>& upper_lines,
                        const std::vector<float>& lower_lines, int split) {
    if (!row_has_ink(gray, box, split, cut)) {
        return split;
    }
    const int guard = std::max(1, static_cast<int>(std::lround(0.5 * deg)));
    const int search = std::max(2, static_cast<int>(std::lround(1.5 * deg)));
    const int min_split =
        upper_lines.empty() ? box.y + 1 : static_cast<int>(std::lround(upper_lines.back())) + guard;
    const int max_split = lower_lines.empty()
                              ? box.y1() - 1
                              : static_cast<int>(std::lround(lower_lines.front())) - guard;
    if (max_split <= min_split) {
        return split;
    }
    for (int distance = 1; distance <= search; ++distance) {
        const int up = split - distance;
        if (up >= min_split && !row_has_ink(gray, box, up, cut)) {
            return up;
        }
        const int down = split + distance;
        if (down <= max_split && !row_has_ink(gray, box, down, cut)) {
            return down;
        }
    }
    return split;
}

// 兼容旧路径：staff/TAB 之间找整行无墨分隔；单 staff+tab 行为不变。
void fill_legacy_pair_rows(const CellContext& ctx, const std::vector<int>& signature_row_cut,
                           const common::Rect& box, std::size_t box_index, SkeletonResult& result,
                           MeasureCrop& measure, MeasureCropImages& images) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const double cut = ctx.cut;
    for (const float y : system.staff_lines) {
        measure.staff_lines.push_back(y - static_cast<float>(box.y));
    }
    int split = find_blank_split(gray, box, system.staff_lines, system.tab_lines, cut,
                                 ctx.blank_split_line_rows);
    if ((split <= box.y || split >= box.y1() - 1) && !system.staff_lines.empty() &&
        !system.tab_lines.empty()) {
        const int mid = static_cast<int>(
            std::lround((system.staff_lines.back() + system.tab_lines.front()) / 2.0));
        const int snapped = snap_split_to_blank(gray, box, cut, system.deg, system.staff_lines,
                                                system.tab_lines, mid);
        if (!row_has_ink(gray, box, snapped, cut)) {
            split = snapped;
        }
    }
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
        // measure 层按 staff_local_box 从整格裁片现裁时才对得上。
        measure.staff_local_box =
            common::Rect{staff_box.x - box.x, 0, staff_box.width, split - box.y};
        measure.tab_local_box =
            common::Rect{0, split + 1 - box.y, box.width, box.y1() - (split + 1)};
        if (ctx.keep_sub_images) {
            images.staff_image = crop_image(ctx.page_image, staff_box);
            images.tab_image = crop_image(ctx.page_image, measure.tab_box);
        }
        for (const float y : system.tab_lines) {
            measure.tab_lines.push_back(y - static_cast<float>(measure.tab_box.y));
        }
        // 系统首格：TAB 行左缘的 "TAB" 谱号字样裁掉，measure 只应看到品数。
        if (box_index == 0) {
            const int clef_cut = tab_clef_cut_x(gray, cut, box, system.tab_lines);
            if (clef_cut > measure.tab_box.x) {
                const int tab_right = measure.tab_box.x1();
                measure.tab_box.width = tab_right - clef_cut;
                measure.tab_box.x = clef_cut;
                measure.tab_local_box.x = clef_cut - box.x;
                measure.tab_local_box.width = tab_right - clef_cut;
                if (ctx.keep_sub_images) {
                    images.tab_image = crop_image(ctx.page_image, measure.tab_box);
                }
            }
        }
        return;
    }
    add_warning(result, "score_split_no_blank", "no ink-free row between staff and TAB", box);
    for (const float y : system.tab_lines) {
        measure.tab_lines.push_back(y - static_cast<float>(box.y));
    }
    // 切分失败时 measure 用整格图；首格仍要裁掉 TAB 谱号字样，否则字母会被当成品数。
    if (box_index == 0) {
        const int clef_cut = tab_clef_cut_x(gray, cut, box, system.tab_lines);
        if (clef_cut > box.x && clef_cut < box.x1()) {
            measure.tab_box = common::Rect{clef_cut, box.y, box.x1() - clef_cut, box.height};
            measure.tab_local_box =
                common::Rect{clef_cut - box.x, 0, box.x1() - clef_cut, box.height};
            if (ctx.keep_sub_images) {
                images.tab_image = crop_image(ctx.page_image, measure.tab_box);
            }
        }
    }
}

// 多行系统（如 staff+staff）：按行间留白切行裁片；无留白退到中线。
void fill_multi_row_crops(const CellContext& ctx, const std::vector<int>& signature_row_cut,
                          const common::Rect& box, std::size_t box_index, SkeletonResult& result,
                          MeasureCrop& measure, MeasureCropImages& images) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const double cut = ctx.cut;
    int target_row = -1;
    for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index) {
        if (system.rows[row_index].kind == RowKind::kStaff && system.rows[row_index].target) {
            target_row = static_cast<int>(row_index);
            break;
        }
    }
    // T14：per-row owned crop（多 staff 系统由 purify cut 填；空=旧路径）。
    const std::vector<purify::RowCrop>* crops = ctx.row_crops;
    const auto crop_at = [crops](std::size_t row_index) -> const purify::RowCrop* {
        if (crops == nullptr || row_index >= crops->size()) {
            return nullptr;
        }
        const purify::RowCrop& crop = (*crops)[row_index];
        if (crop.image.empty() || crop.box.empty() || crop.image.width != crop.box.width ||
            crop.image.height != crop.box.height) {
            return nullptr;
        }
        return &crop;
    };
    // 音乐行几何 = staff/TAB 且 >=2 线位；kNumber 等（T13/T14 定义为无几何的 mark 行）不参与
    // crop 完整性检查/空白行切分，仅保留零高占位 MeasureRow（T16 只读 staff/TAB 行）。
    const auto is_geometry_row = [&system](std::size_t row_index) {
        const SystemRow& row = system.rows[row_index];
        return (row.kind == RowKind::kStaff || row.kind == RowKind::kTab) && row.lines.size() >= 2;
    };
    std::vector<int> geometry_rows;
    for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index) {
        if (is_geometry_row(row_index))
            geometry_rows.push_back(static_cast<int>(row_index));
    }
    bool all_cropped = !geometry_rows.empty();
    for (const int row_index : geometry_rows) {
        all_cropped = all_cropped && crop_at(static_cast<std::size_t>(row_index)) != nullptr;
    }
    std::vector<common::Rect> row_boxes(system.rows.size());
    int row_top = box.y;
    if (all_cropped) {
        // T14 ownership/cut 的 crop.box y 是权威行界；不再做空白行切分。
        for (const int row_index : geometry_rows) {
            const purify::RowCrop& crop = *crop_at(static_cast<std::size_t>(row_index));
            row_boxes[static_cast<std::size_t>(row_index)] = {box.x, crop.box.y, box.width,
                                                              crop.box.height};
        }
    } else if (!geometry_rows.empty()) {
        for (std::size_t g = 0; g < geometry_rows.size(); ++g) {
            const int row_index = geometry_rows[g];
            int row_bottom = box.y1();
            if (g + 1 < geometry_rows.size()) {
                const int next_index = geometry_rows[g + 1];
                const std::vector<float>& lines =
                    system.rows[static_cast<std::size_t>(row_index)].lines;
                const std::vector<float>& next_lines =
                    system.rows[static_cast<std::size_t>(next_index)].lines;
                int split = find_blank_split(gray, box, lines, next_lines, cut);
                if (split <= row_top || split >= box.y1() - 1) {
                    split =
                        static_cast<int>(std::lround((lines.back() + next_lines.front()) / 2.0));
                    split = std::clamp(split, row_top + 1, box.y1() - 2);
                }
                split = snap_split_to_blank(gray, box, cut, system.deg, lines, next_lines, split);
                if (row_has_ink(gray, box, split, cut)) {
                    add_warning(result, "crop_boundary_ink", "row split still has ink after snap",
                                common::Rect{box.x, split, box.width, 1});
                }
                row_bottom = split;
            }
            row_boxes[static_cast<std::size_t>(row_index)] =
                common::Rect{box.x, row_top, box.width, std::max(1, row_bottom - row_top)};
            row_top = row_bottom;
        }
        // 混合情形（T14 对 multi-staff 的几何行填 crop）：有 crop 的行用 crop y 界。
        for (const int row_index : geometry_rows) {
            if (const purify::RowCrop* crop = crop_at(static_cast<std::size_t>(row_index))) {
                common::Rect& row_box = row_boxes[static_cast<std::size_t>(row_index)];
                row_box.y = crop->box.y;
                row_box.height = crop->box.height;
            }
        }
    }
    // 非几何行（kNumber 等）只保留零高占位；T16 只读 staff/TAB 行。
    for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index)
        if (!is_geometry_row(row_index))
            row_boxes[row_index] = {box.x, box.y, box.width, 0};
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
        if (row_box.height <= 0)
            continue;
        if (cut_x > row_box.x && cut_x < row_box.x1()) {
            row_box.width = row_box.x1() - cut_x;
            row_box.x = cut_x;
        }
    }
    // 系统首格：TAB 行左缘的 "TAB" 谱号字样裁掉（与单行路径同一条检测）。
    if (box_index == 0) {
        for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index) {
            if (system.rows[row_index].kind != RowKind::kTab || !is_geometry_row(row_index)) {
                continue;
            }
            common::Rect& row_box = row_boxes[row_index];
            if (row_box.height <= 0)
                continue;
            const int clef_cut = tab_clef_cut_x(gray, cut, row_box, system.rows[row_index].lines);
            if (clef_cut > row_box.x && clef_cut < row_box.x1()) {
                const int row_right = row_box.x1();
                row_box.width = row_right - clef_cut;
                row_box.x = clef_cut;
            }
            break;
        }
    }
    for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index) {
        const SystemRow& system_row = system.rows[row_index];
        MeasureRow row;
        row.kind = system_row.kind;
        row.track = system_row.track;
        row.staff = system_row.staff;
        row.instrument = system_row.instrument;
        row.transpose_semitones = system_row.transpose_semitones;
        row.target = system_row.target;
        row.row_index = static_cast<int>(row_index);
        row.clef = system_row.clef;
        row.clef_explicit = system_row.clef_explicit;
        row.key_fifths = system_row.key_fifths;
        row.key_explicit = system_row.key_explicit;
        // T14：有 owned crop 时从 crop.image 切片（含 header/signature 左切后的行盒）；多行系统
        // 即使 keep_crop_sub_images=false 也填行图，保证 measure 读到的是去外来墨迹的行。
        common::Image row_image;
        bool used_crop = false;
        if (const purify::RowCrop* crop = crop_at(row_index)) {
            const common::Rect& planned = row_boxes[row_index];
            const int x0 = std::max(planned.x, crop->box.x);
            const int x1 = std::min(planned.x1(), crop->box.x1());
            const int y0 = std::max(planned.y, crop->box.y);
            const int y1 = std::min(planned.y1(), crop->box.y1());
            if (x1 > x0 && y1 > y0) {
                row.box = common::Rect{x0, y0, x1 - x0, y1 - y0};
                row.local_box = common::Rect{row.box.x - box.x, row.box.y - box.y, row.box.width,
                                             row.box.height};
                row_image = crop_image(crop->image, common::Rect{row.box.x - crop->box.x,
                                                                 row.box.y - crop->box.y,
                                                                 row.box.width, row.box.height});
                const std::vector<float>& source_lines =
                    crop->lines.empty() ? system_row.lines : crop->lines;
                const float line_origin =
                    (crop->lines.empty() ? 0.0f : static_cast<float>(crop->box.y)) -
                    static_cast<float>(row.box.y);
                row.lines.reserve(source_lines.size());
                for (const float y : source_lines)
                    row.lines.push_back(y + line_origin);
                used_crop = true;
            }
        }
        if (!used_crop) {
            row.box = row_boxes[row_index];
            // local_box 始终填写（keep_crop_sub_images=false 时 measure 依此从整格裁片现裁）。
            row.local_box =
                common::Rect{row.box.x - box.x, row.box.y - box.y, row.box.width, row.box.height};
            if (ctx.keep_sub_images && row.box.height > 0) {
                row_image = crop_image(ctx.page_image, row.box);
            }
            row.lines.reserve(system_row.lines.size());
            for (const float y : system_row.lines) {
                row.lines.push_back(y - static_cast<float>(row.box.y));
            }
        }
        measure.rows.push_back(std::move(row));
        // 行图与 MeasureCrop.rows 同下标；无行图时占一个空 Image 保持对齐。
        images.rows.push_back(std::move(row_image));
    }
    // 兼容字段：目标 staff 行 + TAB 行（T15/T16：legacy staff_* 始终是目标轨）；多行由 rows 读。
    // box 始终填（measure 据此在 keep_crop_sub_images=false 时现裁），子图按开关决定。
    bool have_staff = false;
    bool have_tab = false;
    for (std::size_t row_index = 0; row_index < measure.rows.size(); ++row_index) {
        const MeasureRow& row = measure.rows[row_index];
        const common::Image& row_image = images.rows[row_index];
        if (row.kind == RowKind::kStaff && row.row_index == target_row) {
            have_staff = true;
            if (ctx.keep_sub_images || !row_image.empty()) {
                images.staff_image = row_image;
            }
            measure.staff_local_box = row.local_box;
            measure.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && !have_tab) {
            have_tab = true;
            if (ctx.keep_sub_images || !row_image.empty()) {
                images.tab_image = row_image;
            }
            measure.tab_box = row.box;
            measure.tab_local_box = row.local_box;
            measure.tab_lines = row.lines;
        }
    }
    if (!have_staff && !measure.rows.empty()) {
        if (ctx.keep_sub_images) {
            images.staff_image = images.image;
        }
        measure.staff_local_box = common::Rect{0, 0, box.width, box.height};
        measure.staff_lines = system.staff_lines;
        for (float& y : measure.staff_lines) {
            y -= static_cast<float>(box.y);
        }
    }
}

// M-79：给 measure 的 slide 检测准备左右各 0.5×TAB spacing 的邻域像素（仅滑线检测用）。
void attach_slide_margins(const CellContext& ctx, MeasureCrop& measure, MeasureCropImages& images) {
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
        images.slide_margin_left =
            crop_image(ctx.page_image,
                       common::Rect{left_x, measure.tab_box.y, margin, measure.tab_box.height});
    }
    const int right_x = measure.tab_box.x1();
    const int right_w = std::min(margin, ctx.page_image.width - right_x);
    if (right_w > 0) {
        images.slide_margin_right =
            crop_image(ctx.page_image,
                       common::Rect{right_x, measure.tab_box.y, right_w, measure.tab_box.height});
    }
}

} // namespace

void fill_measure_rows(const CellContext& ctx, const std::vector<int>& signature_row_cut,
                       const common::Rect& box, std::size_t box_index, SkeletonResult& result,
                       MeasureCrop& measure, MeasureCropImages& images) {
    const SystemCore& system = ctx.system;
    const bool legacy_pair = system.rows.size() == 2 && system.rows[0].kind == RowKind::kStaff &&
                             system.rows[1].kind == RowKind::kTab;
    if (legacy_pair) {
        fill_legacy_pair_rows(ctx, signature_row_cut, box, box_index, result, measure, images);
    } else {
        fill_multi_row_crops(ctx, signature_row_cut, box, box_index, result, measure, images);
    }
    attach_slide_margins(ctx, measure, images);
    // 行图恒与 measure.rows 同长（legacy pair 的 rows 为空 → 行图也为空）。
    images.rows.resize(measure.rows.size());
}

} // namespace aiaomr::skeleton::detail
