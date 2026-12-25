#include "internal.hpp"
#include "../system/common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// 单格裁片主体：左右边界装饰裁切、系统内签名左切、纵向外扩对齐空白行、crop 与格子元数据落表。
// 行切分与子裁片在 measure_cell_rows.cpp，header 切线在 header_cut.cpp；
// 由 system_plan.cpp 的 process_system_plan 逐格调用。

namespace aiaomr::skeleton::detail {
namespace {
constexpr int kMaxCropPx = 6144;
}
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
bool snap_vertical_crop_to_blank(const Gray& gray, common::Rect& box, int x0, int x1, double cut,
                                 int y_min, int y_max) {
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
    // header 切线/空白列沿用“线带几何行不算墨”：线行几何由实际上下沿求出，不写死 pad；
    // 字形模板本身仍用逐像素 pure-line band（保留线带内的字形笔画）。
    const LineInkMask line_mask = line_ink_mask(gray, cut, 0, top, gray.width, bottom, line_ys);
    std::vector<uint8_t> line_row(static_cast<std::size_t>(gray.height), 0);
    for (const LineInkSpan& span : line_mask.spans) {
        if (!span.valid()) {
            continue;
        }
        for (int y = span.top; y <= span.bottom; ++y) {
            line_row[static_cast<std::size_t>(y)] = 1;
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

// 小节框内命中该格的 barline 记号（系统局部 box 索引）；未命中返回 nullptr。
const BarlineHit* barline_hit_at(const StructureMarks& marks, std::size_t box) {
    for (const BarlineHit& hit : marks.barlines) {
        if (hit.box == static_cast<int>(box)) {
            return &hit;
        }
    }
    return nullptr;
}

// ← 左右边界装饰（小节线/反复记号圆点）向内裁：先按像素证据，再按 marks 边界类型补足。
// 反复记号 = 小节线 + 圆点，宽于普通小节线；像素法在"装饰宽到接近搜索窗"时会保守放弃。
void trim_boundary_decorations(const CellContext& ctx, std::size_t box_index,
                               common::Rect& content) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const SkeletonThresholds& thresholds = ctx.thresholds;
    const double cut = ctx.cut;
    const double trim_search = thresholds.crop.boundary_trim_search_deg;
    // header 已裁过的首格：左缘不是小节线，再跑装饰裁切会把紧贴左缘的首个音符切掉。
    int trim_left = (box_index == 0 && ctx.header_cut.header_clipped)
                        ? 0
                        : decoration_trim_px(gray, cut, system, content.x, +1, trim_search);
    int trim_right = decoration_trim_px(gray, cut, system, content.x1() - 1, -1, trim_search);
    // - left_edge=false 的 {box i, kind} 表示第 i 格右缘（与下一格共享边界）；
    // - left_edge=true 表示记号在第 i 格左缘（系统首 |: 等）。
    const int repeat_trim =
        static_cast<int>(std::lround((thresholds.common.repeat_dot_reach_deg + 0.8) * system.deg));
    const BarlineHit* own_hit = barline_hit_at(ctx.marks, box_index);
    if (own_hit != nullptr && own_hit->left_edge &&
        (own_hit->kind == BarlineKind::kRepeatStart || own_hit->kind == BarlineKind::kRepeatBoth)) {
        trim_left = std::max(trim_left, repeat_trim);
    }
    if (box_index > 0) {
        const BarlineHit* prev_hit = barline_hit_at(ctx.marks, box_index - 1);
        if (prev_hit != nullptr && !prev_hit->left_edge &&
            (prev_hit->kind == BarlineKind::kRepeatStart ||
             prev_hit->kind == BarlineKind::kRepeatBoth)) {
            trim_left = std::max(trim_left, repeat_trim);
        }
    }
    if (own_hit != nullptr && !own_hit->left_edge &&
        (own_hit->kind == BarlineKind::kRepeatEnd || own_hit->kind == BarlineKind::kRepeatBoth)) {
        trim_right = std::max(trim_right, repeat_trim);
    }
    if (trim_left + trim_right < content.width - 4) {
        content.x += trim_left;
        content.width -= trim_left + trim_right;
    }
}

// 系统内换调/换谱号/换拍号字形左切：先试整格左移（staff+TAB 带都不含墨的空白列），
// 整格切不动时退回逐行切 staff 行（签名只在 staff 带，TAB 行保持原样）。
// 返回逐行切线（系统行下标；0=不切）；整格左切成功时同时收窄 content。
std::vector<int> resolve_signature_cuts(const CellContext& ctx, std::size_t box_index,
                                        common::Rect& content, SkeletonResult& result) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const SkeletonThresholds& thresholds = ctx.thresholds;
    const double cut = ctx.cut;
    struct SigRow {
        const std::vector<float>* lines{nullptr};
    };
    // 签名左切：兼容旧路径（system.rows 为空时只有一条 staff 行）。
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
    if (ctx.signatures == nullptr || box_index >= ctx.signatures->size() || signature_rows == 0) {
        return signature_row_cut;
    }
    std::vector<int> row_right(signature_rows, 0);
    for (const SignatureGlyph& glyph : (*ctx.signatures)[box_index]) {
        const std::size_t row_index = static_cast<std::size_t>(
            std::clamp(glyph.row_index, 0, static_cast<int>(signature_rows) - 1));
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
        if (row_index < system.rows.size() && system.rows[row_index].kind == RowKind::kStaff &&
            system.rows[row_index].lines.size() >= 2) {
            row_lines = &system.rows[row_index].lines;
        } else if (row_index < sig_rows.size()) {
            row_lines = sig_rows[row_index].lines;
        }
        if (row_lines == nullptr) {
            continue;
        }
        const int y0 = static_cast<int>(
            std::lround(row_lines->front() - thresholds.header.band_pad_deg * system.deg));
        const int y1 = static_cast<int>(std::lround(row_lines->back() +
                                                    thresholds.header.band_pad_deg * system.deg)) +
                       1;
        const int extend = std::max(2, static_cast<int>(std::lround(2.0 * system.deg)));
        const int blank =
            next_blank_column(gray, row_right[row_index] + pad, y0, y1, cut, *row_lines, extend);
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
    if (max_cut <= content.x) {
        return signature_row_cut;
    }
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
        const int y0 =
            static_cast<int>(std::lround(*std::min_element(band_lines.begin(), band_lines.end()) -
                                         thresholds.header.band_pad_deg * system.deg));
        const int y1 =
            static_cast<int>(std::lround(*std::max_element(band_lines.begin(), band_lines.end()) +
                                         thresholds.header.band_pad_deg * system.deg)) +
            1;
        const int extend = std::max(2, static_cast<int>(std::lround(2.0 * system.deg)));
        const int blank = next_blank_column(gray, max_cut, y0, y1, cut, band_lines, extend);
        const int safe = blank > 0 ? safe_header_cut(gray, std::min(content.x1() - 4, blank),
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
    return signature_row_cut;
}

struct CellCrop {
    common::Rect box;
    common::Image image;
};

// 超高音符/符梁可能伸出五线带：先按墨迹纵向外扩，再补 crop margin 并对齐无墨行，最后裁图。
// 返回 false 表示裁片为空（已追加 measure_crop_empty warning）。
bool crop_cell_image(const CellContext& ctx, const common::Rect& content, SkeletonResult& result,
                     CellCrop& cell_crop) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const SkeletonThresholds& thresholds = ctx.thresholds;
    const double cut = ctx.cut;
    // 超高音符/符梁可能伸出五线带：最多再上下各扩 12 deg 覆盖该小节 x 区间的暗墨迹。
    constexpr double kMaxInkExtendDeg = 12.0;
    common::Rect with_ink =
        expand_box_to_ink(gray, content, kMaxInkExtendDeg, system.deg, gray.height, cut,
                          ctx.neighbor_top, ctx.neighbor_bottom);
    // 空白容差找不到的孤立高音（加线与五线带之间空白 > 1deg）用加线证据补上。
    with_ink =
        expand_box_to_ledger(gray, with_ink, system, cut, ctx.neighbor_top, ctx.neighbor_bottom);
    cell_crop.box =
        expand_box_vertical(with_ink, thresholds.crop.crop_margin_deg, system.deg, gray.height);
    if (!snap_vertical_crop_to_blank(gray, cell_crop.box, content.x, content.x1(), cut,
                                     ctx.neighbor_top, ctx.neighbor_bottom)) {
        add_warning(result, "crop_boundary_ink",
                    "horizontal crop boundary still has ink after vertical snap", cell_crop.box);
    }
    cell_crop.image = crop_image(ctx.page_image, cell_crop.box);
    if (cell_crop.image.empty()) {
        add_warning(result, "measure_crop_empty", "measure crop is empty", cell_crop.box);
        return false;
    }
    if (cell_crop.image.width > kMaxCropPx || cell_crop.image.height > kMaxCropPx) {
        add_warning(result, "crop_scaled", "crop exceeds max_crop_px (not scaled in M2)",
                    cell_crop.box);
    }
    return true;
}

// measure 元数据：格号/坐标/多小节休止/印刷号链/系统内拍号字形排除区（裁图另填）。
void fill_measure_meta(const CellContext& ctx, std::size_t box_index, const common::Rect& box,
                       int& measure_index, int& expected_printed, SkeletonResult& result,
                       MeasureCrop& measure) {
    const SystemCore& system = ctx.system;
    const PrintedChain& printed = ctx.printed;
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
        measure.glyph_exclusions.push_back(common::Rect{event.box.x - box.x, event.box.y - box.y,
                                                        event.box.width, event.box.height});
    }
}

} // namespace

bool build_measure_cell(const CellContext& ctx, std::size_t box_index, int& measure_index,
                        int& expected_printed, SkeletonResult& result, MeasureCrop& measure) {
    // 先裁掉左右边界装饰（小节线/反复记号圆点），再纵向外扩；横向不外扩，
    // 避免把邻格的小节线/反复记号带进裁片（M3 读 TAB 只需要小节内容）。
    common::Rect content = ctx.boxes[box_index];
    trim_boundary_decorations(ctx, box_index, content);
    const std::vector<int> signature_row_cut =
        resolve_signature_cuts(ctx, box_index, content, result);
    CellCrop cell_crop;
    if (!crop_cell_image(ctx, content, result, cell_crop)) {
        return false;
    }
    measure.image = std::move(cell_crop.image);
    fill_measure_meta(ctx, box_index, cell_crop.box, measure_index, expected_printed, result,
                      measure);
    fill_measure_rows(ctx, signature_row_cut, cell_crop.box, box_index, result, measure);
    return true;
}

} // namespace aiaomr::skeleton::detail
