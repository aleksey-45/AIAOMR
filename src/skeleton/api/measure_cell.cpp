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

common::Image crop_cell_image(const CellContext& ctx, const common::Rect& page_rect) {
    return crop_image(ctx.page_image, common::Rect{page_rect.x - ctx.image_origin_x,
                                                   page_rect.y - ctx.image_origin_y,
                                                   page_rect.width, page_rect.height});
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

int next_blank_column(const Gray& gray, int start, int y0, int y1, double cut,
                      const std::vector<float>& line_ys, int max_extend) {
    if (gray.empty() || max_extend <= 0) {
        return 0;
    }
    const int top = std::clamp(y0, 0, gray.height - 1);
    const int bottom = std::clamp(y1, top + 1, gray.height);
    // header 切线/空白列沿用“线带几何行不算墨”：线行几何由实际上下沿求出，不写死 pad；
    // 只消费几何 spans（与 line_ink_mask().spans 同口径），不构建逐像素 erased mask。
    const std::vector<LineInkSpan> spans =
        line_ink_geometry_spans(gray, cut, 0, gray.width, line_ys);
    const std::vector<uint8_t> line_row = line_geometry_rows(gray.height, line_ys, spans);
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

const BarlineHit* barline_hit_at(const StructureMarks& marks, std::size_t box) {
    for (const BarlineHit& hit : marks.barlines) {
        if (hit.box == static_cast<int>(box)) {
            return &hit;
        }
    }
    return nullptr;
}

int repeat_decoration_trim_edge(const Gray&, const SystemCore&, double, int, int, int, int, int);

void trim_boundary_decorations(const CellContext& ctx, std::size_t box_index,
                               common::Rect& content) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const SkeletonThresholds& thresholds = ctx.thresholds;
    const double cut = ctx.cut;
    const double trim_search = thresholds.crop.boundary_trim_search_deg;
    const int repeat_trim =
        static_cast<int>(std::lround((thresholds.common.repeat_dot_reach_deg + 0.8) * system.deg));
    // header 已裁过的首格：左缘不是小节线，再跑装饰裁切会把紧贴左缘的首个音符切掉。
    int trim_left = (box_index == 0 && ctx.header_cut.header_clipped)
                        ? 0
                        : decoration_trim_px(gray, cut, system, content.x, +1, trim_search);
    int trim_right = decoration_trim_px(gray, cut, system, content.x1() - 1, -1, trim_search);
    const BarlineHit* own_hit = barline_hit_at(ctx.marks, box_index);
    const BarlineHit* prev_hit = box_index > 0 ? barline_hit_at(ctx.marks, box_index - 1) : nullptr;
    const auto repeat_start_like = [](const BarlineHit* hit, bool left) {
        return hit != nullptr && hit->left_edge == left &&
               (hit->kind == BarlineKind::kRepeatStart || hit->kind == BarlineKind::kRepeatBoth);
    };
    const auto repeat_end_like = [](const BarlineHit* hit) {
        return hit != nullptr && !hit->left_edge &&
               (hit->kind == BarlineKind::kRepeatEnd || hit->kind == BarlineKind::kRepeatBoth);
    };
    if (repeat_start_like(own_hit, true) || repeat_start_like(prev_hit, false)) {
        int start = content.x;
        if (box_index == 0 && ctx.header_cut.header_clipped) {
            for (const int cut_x : ctx.header_cut.row_cut_x) {
                start = std::max(start, cut_x);
            }
        }
        const int edge = repeat_decoration_trim_edge(gray, system, cut, start, +1, content.x,
                                                     content.x1(), repeat_trim);
        if (edge > content.x) {
            trim_left = std::max(trim_left, edge - content.x);
        }
    }
    if (repeat_end_like(own_hit)) {
        const int edge = repeat_decoration_trim_edge(gray, system, cut, content.x1() - 1, -1,
                                                     content.x, content.x1(), repeat_trim);
        if (edge > 0 && edge < content.x1()) {
            trim_right = std::max(trim_right, content.x1() - edge);
        }
    }
    if (trim_left + trim_right < content.width - 4) {
        content.x += trim_left;
        content.width -= trim_left + trim_right;
    }
}

std::vector<int> resolve_signature_cuts(const CellContext& ctx, std::size_t box_index,
                                        common::Rect& content, SkeletonResult& result) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const SkeletonThresholds& thresholds = ctx.thresholds;
    const double cut = ctx.cut;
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

bool crop_cell_image(const CellContext& ctx, const common::Rect& content, SkeletonResult& result,
                     CellCrop& cell_crop) {
    const SystemCore& system = ctx.system;
    const Gray& gray = ctx.gray;
    const SkeletonThresholds& thresholds = ctx.thresholds;
    const double cut = ctx.cut;
    constexpr double kMaxInkExtendDeg = 12.0;
    common::Rect with_ink =
        expand_box_to_ink(gray, content, kMaxInkExtendDeg, system.deg, gray.height, cut,
                          ctx.neighbor_top, ctx.neighbor_bottom);
    with_ink =
        expand_box_to_ledger(gray, with_ink, system, cut, ctx.neighbor_top, ctx.neighbor_bottom);
    cell_crop.box =
        expand_box_vertical(with_ink, thresholds.crop.crop_margin_deg, system.deg, gray.height);
    if (!snap_vertical_crop_to_blank(gray, cell_crop.box, content.x, content.x1(), cut,
                                     ctx.neighbor_top, ctx.neighbor_bottom)) {
        add_warning(result, "crop_boundary_ink",
                    "horizontal crop boundary still has ink after vertical snap", cell_crop.box);
    }
    cell_crop.image = crop_cell_image(ctx, cell_crop.box);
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

// 反复记号（barline+dots）边界装饰的实际范围：从 start_x 沿 direction 找首段装饰 ink（允许
// <=0.5deg 的内部空隙：细/粗双线、bar↔dots），其后 >0.5deg 的空白列即安全边界；装饰 ink
// 跨度超过 upper_bound（repeat_trim）视为混入音乐，不裁（-1）。返回新内容边缘（+1: 左缘 x；
// -1: 右缘 x1），-1=不裁；落点保证在装饰后的空白列，不吃首音。
int repeat_decoration_trim_edge(const Gray& gray, const SystemCore& system, double cut, int start_x,
                                int direction, int content_x0, int content_x1, int upper_bound) {
    const double deg = static_cast<double>(system.deg);
    if (gray.empty() || deg <= 0.0 || upper_bound <= 0 || content_x1 <= content_x0) {
        return -1;
    }
    if (system.staff_lines.empty() && system.tab_lines.empty()) {
        return -1;
    }
    const float top_line =
        system.staff_lines.empty() ? system.tab_lines.front() : system.staff_lines.front();
    const float bottom_line =
        system.tab_lines.empty() ? system.staff_lines.back() : system.tab_lines.back();
    const int y0 = std::max(0, static_cast<int>(std::lround(top_line - 0.5 * deg)));
    const int y1 =
        std::min(gray.height, static_cast<int>(std::lround(bottom_line + 0.5 * deg)) + 1);
    std::vector<int> line_rows;
    for (const float line_y : system.staff_lines) {
        line_rows.push_back(static_cast<int>(std::lround(line_y)));
    }
    for (const float line_y : system.tab_lines) {
        line_rows.push_back(static_cast<int>(std::lround(line_y)));
    }
    // 谱线有 2-3px 线宽/抗锯齿，行位可能偏 ±2px；只排 ±1 会让每列都算 ink，扫描永远
    // 找不到空白列。容差随 deg 轻微放大（机械像素量，非判定阈值）。
    const int line_pad = std::max(2, static_cast<int>(std::lround(0.1 * deg)));
    const auto is_line_row = [&line_rows, line_pad](int y) {
        for (const int line : line_rows) {
            if (std::abs(y - line) <= line_pad) {
                return true;
            }
        }
        return false;
    };
    const auto column_has_ink = [&](int x) {
        for (int y = y0; y < y1; ++y) {
            if (!is_line_row(y) && static_cast<double>(gray.at(x, y)) < cut) {
                return true;
            }
        }
        return false;
    };
    const int gap = std::max(2, static_cast<int>(std::lround(0.5 * deg)));
    int first_ink = -1;
    int last_ink = -1;
    int blank_run = 0;
    for (int x = start_x; x >= content_x0 && x < content_x1; x += direction) {
        if (column_has_ink(x)) {
            if (first_ink < 0) {
                first_ink = x;
            }
            last_ink = x;
            blank_run = 0;
            if (std::abs(last_ink - first_ink) + 1 > upper_bound) {
                return -1; // 装饰带已宽于 repeat 上界：混入音乐，宁可不裁
            }
        } else if (first_ink >= 0 && ++blank_run > gap) {
            return direction > 0 ? last_ink + 1 : last_ink;
        }
    }
    return -1;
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
                        int& expected_printed, SkeletonResult& result, MeasureCrop& measure,
                        MeasureCropImages& images) {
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
    images.image = std::move(cell_crop.image);
    fill_measure_meta(ctx, box_index, cell_crop.box, measure_index, expected_printed, result,
                      measure);
    fill_measure_rows(ctx, signature_row_cut, cell_crop.box, box_index, result, measure, images);
    return true;
}

} // namespace aiaomr::skeleton::detail
