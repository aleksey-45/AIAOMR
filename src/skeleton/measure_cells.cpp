#include "api_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace aiaomr::skeleton::detail {
namespace {

int row_ink_count(const Gray& gray, int y, int x0, int x1, double cut) {
    if (gray.empty() || y < 0 || y >= gray.height) {
        return 0;
    }
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    int count = 0;
    for (int x = left; x < right; ++x) {
        if (static_cast<double>(gray.at(x, y)) < cut) {
            ++count;
        }
    }
    return count;
}

// 横向裁线（上下边界）必须落在无墨行：边界行有墨时向外扩，直到空白行或邻系统边界。
bool snap_vertical_crop_to_blank(const Gray& gray, common::Rect& box, int x0, int x1,
                                 double cut, int y_min, int y_max) {
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    int top = std::max(0, box.y);
    int bottom = std::min(gray.height, box.y1());
    const int top_floor = std::max(0, y_min);
    const int bottom_ceil = std::min(gray.height, y_max > 0 ? y_max : gray.height);
    while (top > top_floor && row_ink_count(gray, top, left, right, cut) > 0) {
        --top;
    }
    while (bottom < bottom_ceil && bottom > top &&
           row_ink_count(gray, bottom - 1, left, right, cut) > 0) {
        ++bottom;
    }
    const bool clean = row_ink_count(gray, top, left, right, cut) == 0 &&
                       row_ink_count(gray, bottom - 1, left, right, cut) == 0;
    if (bottom > top) {
        box.y = top;
        box.height = bottom - top;
    }
    return clean;
}


// 从 start 向右找第一条“除谱线外无墨”的空白列（最多 max_extend px）。
// 斜体字形/检测窗口截断会让 item 右缘小于真实墨迹右缘，单靠向左搜索会切进字里。
int next_blank_column(const Gray& gray, int start, int y0, int y1, double cut,
                      const std::vector<float>& line_ys, int max_extend) {
    if (gray.empty() || max_extend <= 0) {
        return 0;
    }
    const int top = std::clamp(y0, 0, gray.height - 1);
    const int bottom = std::clamp(y1, top + 1, gray.height);
    std::vector<uint8_t> line_row(static_cast<std::size_t>(gray.height), 0);
    for (const float line_y : line_ys) {
        const int center = static_cast<int>(std::lround(line_y));
        for (int y = center - 2; y <= center + 2; ++y) {
            if (y >= 0 && y < gray.height) {
                line_row[static_cast<std::size_t>(y)] = 1;
            }
        }
    }
    const auto column_has_ink = [&](int column) {
        for (int y = top; y < bottom; ++y) {
            if (line_row[static_cast<std::size_t>(y)] == 0 && gray.at(column, y) < cut) {
                return true;
            }
        }
        return false;
    };
    int column = std::max(0, start);
    for (int offset = 0; offset <= max_extend && column < gray.width; ++offset, ++column) {
        if (!column_has_ink(column)) {
            return column;
        }
    }
    return 0;
}

}  // namespace


bool build_measure_cell(const CellContext& ctx, std::size_t box_index, int& measure_index,
                        int& expected_printed, SkeletonResult& result, MeasureCrop& measure) {
    const SkeletonThresholds& thresholds = ctx.thresholds;
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const StructureMarks& marks = ctx.marks;
    const PrintedChain& printed = ctx.printed;
    const double cut = ctx.cut;
    const common::Rect& grid_box = ctx.boxes[box_index];
    const bool legacy_pair =
        system.rows.size() == 2 && system.rows[0].kind == RowKind::kStaff &&
        system.rows[1].kind == RowKind::kTab;
    // 先裁掉左右边界装饰（小节线/反复记号圆点），再纵向外扩；横向不外扩，
    // 避免把邻格的小节线/反复记号带进裁片（M3 读 TAB 只需要小节内容）。
    common::Rect content = grid_box;
    const double trim_search = thresholds.crop.boundary_trim_search_deg;
    // header 已裁过的首格：左缘不是小节线，再跑装饰裁切会把紧贴左缘的首个音符切掉。
    int trim_left = (box_index == 0 && ctx.header_cut.header_clipped)
                        ? 0
                        : decoration_trim_px(gray, cut, system, content.x, +1, trim_search);
    int trim_right =
        decoration_trim_px(gray, cut, system, content.x1() - 1, -1, trim_search);
    // 反复记号 = 小节线 + 圆点，宽于普通小节线；像素法在"装饰宽到接近搜索窗"
    // 时会保守放弃，所以按 marks 的边界类型补足：
    // - left_edge=false 的 {box i, kind} 表示第 i 格右缘（与下一格共享边界）；
    // - left_edge=true 表示记号在第 i 格左缘（系统首 |: 等）。
    const auto bar_hit = [&marks](std::size_t box) -> const BarlineHit* {
        for (const BarlineHit& hit : marks.barlines) {
            if (hit.box == static_cast<int>(box)) {
                return &hit;
            }
        }
        return nullptr;
    };
    const int repeat_trim = static_cast<int>(
        std::lround((thresholds.marks.repeat_dot_reach_deg + 0.8) * system.deg));
    const BarlineHit* own_hit = bar_hit(box_index);
    if (own_hit != nullptr && own_hit->left_edge &&
        (own_hit->kind == BarlineKind::kRepeatStart ||
         own_hit->kind == BarlineKind::kRepeatBoth)) {
        trim_left = std::max(trim_left, repeat_trim);
    }
    if (box_index > 0) {
        const BarlineHit* prev_hit = bar_hit(box_index - 1);
        if (prev_hit != nullptr && !prev_hit->left_edge &&
            (prev_hit->kind == BarlineKind::kRepeatStart ||
             prev_hit->kind == BarlineKind::kRepeatBoth)) {
            trim_left = std::max(trim_left, repeat_trim);
        }
    }
    if (own_hit != nullptr && !own_hit->left_edge &&
        (own_hit->kind == BarlineKind::kRepeatEnd ||
         own_hit->kind == BarlineKind::kRepeatBoth)) {
        trim_right = std::max(trim_right, repeat_trim);
    }
    if (trim_left + trim_right < content.width - 4) {
        content.x += trim_left;
        content.width -= trim_left + trim_right;
    }
    // 系统内换调/换谱号/换拍号字形：先试整格左移（staff+TAB 带都不含墨的空白列）；
    // 整格切不动时退回逐行切 staff 行（签名只在 staff 带，TAB 行保持原样）。
    // 签名左切：兼容旧路径（system.rows 为空时只有一条 staff 行）。
    struct SigRow {
        const std::vector<float>* lines{nullptr};
    };
    std::vector<SigRow> sig_rows;
    for (const SystemRow& row : system.rows) {
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            sig_rows.push_back(SigRow{&row.lines});
        }
    }
    if (sig_rows.empty() && system.staff_lines.size() >= 2) {
        sig_rows.push_back(SigRow{&system.staff_lines});
    }
    const std::size_t signature_rows = std::max(sig_rows.size(), system.rows.size());
    std::vector<int> signature_row_cut(signature_rows, 0);
    if (ctx.signatures != nullptr && box_index < ctx.signatures->size() &&
        signature_rows > 0) {
        std::vector<int> row_right(signature_rows, 0);
        for (const SignatureGlyph& glyph : (*ctx.signatures)[box_index]) {
            const std::size_t row_index = static_cast<std::size_t>(std::clamp(
                glyph.row_index, 0, static_cast<int>(signature_rows) - 1));
            row_right[row_index] = std::max(row_right[row_index], glyph.box.x1());
        }
        const int pad =
            std::max(1, static_cast<int>(std::lround(0.25 * static_cast<double>(system.deg))));
        const int max_back =
            std::max(2, static_cast<int>(std::lround(0.6 * static_cast<double>(system.deg))));
        for (std::size_t row_index = 0; row_index < signature_rows; ++row_index) {
            if (row_right[row_index] <= 0) {
                continue;
            }
            const std::vector<float>* row_lines = nullptr;
            if (row_index < system.rows.size() &&
                system.rows[row_index].kind == RowKind::kStaff &&
                system.rows[row_index].lines.size() >= 2) {
                row_lines = &system.rows[row_index].lines;
            } else if (row_index < sig_rows.size()) {
                row_lines = sig_rows[row_index].lines;
            }
            if (row_lines == nullptr) {
                continue;
            }
            const int y0 = static_cast<int>(std::lround(
                row_lines->front() - thresholds.header.band_pad_deg * system.deg));
            const int y1 = static_cast<int>(std::lround(
                               row_lines->back() + thresholds.header.band_pad_deg * system.deg)) +
                           1;
            const int extend = std::max(2, static_cast<int>(std::lround(2.0 * system.deg)));
            const int blank = next_blank_column(gray, row_right[row_index] + pad, y0, y1, cut,
                                                *row_lines, extend);
            if (blank <= 0) {
                continue;
            }
            const int candidate = std::min(content.x1() - 4, blank);
            const int safe =
                safe_header_cut(gray, candidate, content.x, y0, y1, cut, *row_lines, max_back);
            if (safe > content.x && safe < content.x1() - 4) {
                signature_row_cut[row_index] = safe;
            }
        }
        int max_cut = 0;
        bool all_cut = true;
        for (std::size_t row_index = 0; row_index < signature_rows; ++row_index) {
            max_cut = std::max(max_cut, signature_row_cut[row_index]);
            if (row_right[row_index] > 0 && signature_row_cut[row_index] <= 0) {
                all_cut = false;
            }
        }
        if (max_cut > content.x) {
            std::vector<float> band_lines = system.staff_lines;
            for (const SystemRow& row : system.rows) {
                if (row.lines.size() >= 2) {
                    band_lines.insert(band_lines.end(), row.lines.begin(), row.lines.end());
                }
            }
            band_lines.insert(band_lines.end(), system.tab_lines.begin(), system.tab_lines.end());
            if (band_lines.size() < 2) {
                band_lines.clear();
            }
            if (band_lines.size() >= 2) {
                const int y0 = static_cast<int>(std::lround(
                    *std::min_element(band_lines.begin(), band_lines.end()) -
                    thresholds.header.band_pad_deg * system.deg));
                const int y1 = static_cast<int>(std::lround(
                                   *std::max_element(band_lines.begin(), band_lines.end()) +
                                   thresholds.header.band_pad_deg * system.deg)) +
                               1;
                const int extend = std::max(2, static_cast<int>(std::lround(2.0 * system.deg)));
                const int blank = next_blank_column(gray, max_cut, y0, y1, cut, band_lines, extend);
                const int safe =
                    blank > 0 ? safe_header_cut(gray, std::min(content.x1() - 4, blank),
                                                content.x, y0, y1, cut, band_lines, max_back)
                              : 0;
                if (safe > content.x && safe < content.x1() - 4) {
                    const int old_x = content.x;
                    content.x = safe;
                    content.width -= safe - old_x;
                    std::fill(signature_row_cut.begin(), signature_row_cut.end(), 0);
                } else if (!all_cut) {
                    add_warning(result, "signature_crop_unsafe",
                                "signature glyph at measure start but no ink-free column after it",
                                common::Rect{content.x, y0, max_cut - content.x, y1 - y0});
                }
            }
        }
    }
    // 超高音符/符梁可能伸出五线带：最多再上下各扩 12 deg 覆盖该小节 x 区间的暗墨迹。
    constexpr double kMaxInkExtendDeg = 12.0;
    const common::Rect with_ink =
        expand_box_to_ink(gray, content, kMaxInkExtendDeg, system.deg, gray.height, cut,
                          ctx.neighbor_top, ctx.neighbor_bottom);
    common::Rect box =
        expand_box_vertical(with_ink, thresholds.crop.crop_margin_deg, system.deg, gray.height);
    if (!snap_vertical_crop_to_blank(gray, box, content.x, content.x1(), cut,
                                     ctx.neighbor_top, ctx.neighbor_bottom)) {
        add_warning(result, "crop_boundary_ink",
                    "horizontal crop boundary still has ink after vertical snap", box);
    }
    common::Image crop = crop_image(ctx.page_image, box);
    if (crop.empty()) {
        add_warning(result, "measure_crop_empty", "measure crop is empty", box);
        return false;
    }
    if (crop.width > thresholds.crop.max_crop_px ||
        crop.height > thresholds.crop.max_crop_px) {
        add_warning(result, "crop_scaled", "crop exceeds max_crop_px (not scaled in M2)", box);
    }
    ++measure_index;
    measure.index = measure_index;
    measure.page = ctx.page_index;
    measure.system = ctx.system_index;
    measure.box = box;
    measure.deg = system.deg;
    measure.multi_rest_count = 1;
    measure.header_clipped = ctx.header_cut.header_clipped && box_index == 0;
    if (box_index < printed.boxes.size()) {
        const BoxPrinted& info = printed.boxes[box_index];
        measure.printed = info.printed;
        if (info.count_digit > 1) {
            measure.multi_rest_count = info.count_digit;
        }
        if (measure.printed > 0) {
            if (expected_printed > 0 && measure.printed != expected_printed) {
                add_warning(result, "printed_chain_broken",
                            "printed " + std::to_string(measure.printed) + " != expected " +
                                std::to_string(expected_printed),
                            box);
            }
            expected_printed = measure.printed + measure.multi_rest_count;
        }
    }
    measure.image = crop;
    // 系统内拍号变更字形在 cell 内部（header 不会裁它）：记成局部排除区，下游检测跳过。
    for (const TimeSigEvent& event : result.meta.time_sig_events) {
        if (event.page != ctx.page_index + 1 || event.system != ctx.system_index) {
            continue;
        }
        const int left = std::max(event.box.x, box.x);
        const int top = std::max(event.box.y, box.y);
        const int right = std::min(event.box.x1(), box.x1());
        const int bottom = std::min(event.box.y1(), box.y1());
        if (right <= left || bottom <= top) {
            continue;
        }
        measure.glyph_exclusions.push_back(common::Rect{
            event.box.x - box.x, event.box.y - box.y, event.box.width, event.box.height});
    }
    if (legacy_pair) {
        // 兼容旧路径：staff/TAB 之间找整行无墨分隔；单 staff+tab 行为不变。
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
                const int header_row_cut = static_cast<std::size_t>(first_staff_row) <
                                                   ctx.header_cut.row_cut_x.size()
                                               ? ctx.header_cut.row_cut_x[static_cast<std::size_t>(
                                                     first_staff_row)]
                                               : 0;
                const int cut_x = std::max(
                    header_row_cut,
                    signature_row_cut[static_cast<std::size_t>(first_staff_row)]);
                if (cut_x > staff_box.x && cut_x < staff_box.x1()) {
                    staff_box.width -= cut_x - staff_box.x;
                    staff_box.x = cut_x;
                }
            }
            measure.tab_box =
                common::Rect{box.x, split + 1, box.width, box.y1() - (split + 1)};
            // staff_image 起点可能因 header/签名切线右移；local box 必须反映这个偏移，
            // measure 层按 staff_local_box 从 measure.image 现裁时才对得上。
            measure.staff_local_box =
                common::Rect{staff_box.x - box.x, 0, staff_box.width, split - box.y};
            measure.tab_local_box = common::Rect{0, split + 1 - box.y, box.width,
                                                 box.y1() - (split + 1)};
            if (ctx.keep_sub_images) {
                measure.staff_image = crop_image(ctx.page_image, staff_box);
                measure.tab_image = crop_image(ctx.page_image, measure.tab_box);
            }
            for (const float y : system.tab_lines) {
                measure.tab_lines.push_back(y - static_cast<float>(measure.tab_box.y));
            }
        } else {
            add_warning(result, "score_split_no_blank", "no ink-free row between staff and TAB",
                        box);
            for (const float y : system.tab_lines) {
                measure.tab_lines.push_back(y - static_cast<float>(box.y));
            }
        }
    } else {
        // 多行系统（如 staff+staff）：按行间留白切行裁片；无留白退到中线。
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
                    split = static_cast<int>(
                        std::lround((lines.back() + next_lines.front()) / 2.0));
                    split = std::clamp(split, row_top + 1, box.y1() - 2);
                }
                row_bottom = split;
            }
            row_boxes.push_back(common::Rect{box.x, row_top, box.width,
                                             std::max(1, row_bottom - row_top)});
            row_top = row_bottom;
        }
        // 多 staff 行：按每行自己的 header 切线/系统内签名切线左移该行裁片（行间可以不对齐）。
        for (std::size_t row_index = 0; row_index < row_boxes.size(); ++row_index) {
            if (system.rows[row_index].kind != RowKind::kStaff) {
                continue;
            }
            const int header_cut_x = row_index < ctx.header_cut.row_cut_x.size()
                                         ? ctx.header_cut.row_cut_x[row_index]
                                         : 0;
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
            row.local_box = common::Rect{row.box.x - box.x, row.box.y - box.y, row.box.width,
                                         row.box.height};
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
    if (!measure.tab_lines.empty() && measure.tab_box.width > 0) {
        std::vector<double> gaps;
        for (std::size_t i = 1; i < measure.tab_lines.size(); ++i) {
            gaps.push_back(static_cast<double>(measure.tab_lines[i] - measure.tab_lines[i - 1]));
        }
        std::sort(gaps.begin(), gaps.end());
        const double spacing = gaps.empty() ? 0.0 : gaps[gaps.size() / 2];
        const int margin = static_cast<int>(std::lround(0.5 * spacing));
        if (margin > 0) {
            const int left_x = measure.tab_box.x - margin;
            if (left_x >= 0) {
                measure.slide_margin_left = crop_image(
                    ctx.page_image,
                    common::Rect{left_x, measure.tab_box.y, margin, measure.tab_box.height});
            }
            const int right_x = measure.tab_box.x1();
            const int right_w = std::min(margin, ctx.page_image.width - right_x);
            if (right_w > 0) {
                measure.slide_margin_right = crop_image(
                    ctx.page_image,
                    common::Rect{right_x, measure.tab_box.y, right_w, measure.tab_box.height});
            }
        }
    }
    return true;
}

}  // namespace aiaomr::skeleton::detail
