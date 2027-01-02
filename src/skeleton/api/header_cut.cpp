#include "internal.hpp"
#include "../system/common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// skeleton 裁片的前置步骤（从 measure_cell.cpp 拆出，保持单文件 <500 行）：
// 上下谱带间空白行定位、系统 header 切线（含 TAB 带挡列时退回只切 staff 行）、
// header 逐行结果回填 layout。

namespace aiaomr::skeleton::detail {

// 上/下谱带的实际线带行并集（页面 y，1=谱线几何行）：只依赖 gray/cut/两组线位，同一系统
// 内每格相同，可由调用方每系统算一次后跨格复用（find_blank_split 的 precomputed 参数）。
std::vector<uint8_t> blank_split_line_rows(const Gray& gray, double cut,
                                           const std::vector<float>& upper_lines,
                                           const std::vector<float>& lower_lines) {
    std::vector<uint8_t> line_rows(static_cast<std::size_t>(gray.height), 0);
    if (upper_lines.empty() || lower_lines.empty() || gray.empty()) {
        return line_rows;
    }
    for (const auto* bands : {&upper_lines, &lower_lines}) {
        for (const LineInkSpan& span : line_ink_spans(gray, cut, 0, gray.width, *bands)) {
            if (!span.valid()) {
                continue;
            }
            for (int y = span.top; y <= span.bottom; ++y) {
                line_rows[static_cast<std::size_t>(y)] = 1;
            }
        }
    }
    return line_rows;
}

// 找上/下两个谱带之间整行无墨的分隔行；返回页面 y，-1 表示没有。
// 小节线/反复记号会竖穿 staff–TAB 间隙，首格的左小节线还常贴着 cell 左缘；判断“整行无墨”
// 时忽略最左/最右 5px（小节线宽度余量），否则这类格永远找不到行间空白行。
// precomputed_line_rows 非空时复用调用方按相同 gray/cut/lines 预计算的线带行并集；空=现算。
int find_blank_split(const Gray& gray, const common::Rect& box,
                     const std::vector<float>& upper_lines, const std::vector<float>& lower_lines,
                     double cut, const std::vector<uint8_t>* precomputed_line_rows) {
    if (upper_lines.empty() || lower_lines.empty() || gray.empty()) {
        return -1;
    }
    constexpr int kEdgeIgnorePx = 5;
    const int x0 = std::clamp(box.x, 0, gray.width);
    const int x1 = std::clamp(box.x1(), 0, gray.width);
    const int y0 = std::max(gray.origin_y, static_cast<int>(std::ceil(upper_lines.back())) + 1);
    const int y1 =
        std::min(gray.storage_bottom() - 1, static_cast<int>(std::floor(lower_lines.front())) - 1);
    if (x1 <= x0 || y1 < y0) {
        return -1;
    }
    int scan_x0 = x0;
    int scan_x1 = x1;
    if (x1 - x0 > 2 * kEdgeIgnorePx + 4) {
        scan_x0 = x0 + kEdgeIgnorePx;
        scan_x1 = x1 - kEdgeIgnorePx;
    }
    // 竖穿 staff–TAB 间隙的竖直结构（小节线/反复线，含 V 帧里被 adaptive_cut 当墨迹的浅灰
    // 小节线）不算“行内容”：否则这类格整行永远判不空。只按“贯穿间隙 ≥85% 行”判定，
    // 音符符干/符梁只穿过一段，仍按墨迹处理，避免从符干中间切。
    std::vector<uint8_t> local_line_rows;
    if (precomputed_line_rows == nullptr) {
        local_line_rows = blank_split_line_rows(gray, cut, upper_lines, lower_lines);
        precomputed_line_rows = &local_line_rows;
    }
    const std::vector<uint8_t>& line_rows = *precomputed_line_rows;
    const int gap_rows = y1 - y0 + 1;
    const int cut_i = static_cast<int>(std::ceil(cut));
    std::vector<uint8_t> vertical(static_cast<std::size_t>(x1 - x0), 0);
    {
        // 行主序累计每列墨迹行数（与按列扫描计数相同，缓存更友好）。
        std::vector<int> column_ink(static_cast<std::size_t>(x1 - x0), 0);
        for (int y = y0; y <= y1; ++y) {
            if (line_rows[static_cast<std::size_t>(y)] != 0)
                continue;
            const uint8_t* row = gray.row(y);
            for (int x = x0; x < x1; ++x)
                column_ink[static_cast<std::size_t>(x - x0)] += row[x] < cut_i ? 1 : 0;
        }
        for (int i = 0; i < x1 - x0; ++i) {
            // 贯穿大部分间隙的竖线（小节线/反复线，含被阈值当墨迹的浅灰小节线）；
            // 音符符干/符梁只穿过间隙一小段，不会命中。
            if (column_ink[static_cast<std::size_t>(i)] * 100 >= gap_rows * 70)
                vertical[static_cast<std::size_t>(i)] = 1;
        }
    }
    int best_start = -1;
    int best_len = 0;
    int run_start = -1;
    for (int y = y0; y <= y1 + 1; ++y) {
        bool blank = y <= y1;
        if (blank) {
            const uint8_t* row = gray.row(y);
            for (int x = scan_x0; x < scan_x1; ++x) {
                if (vertical[static_cast<std::size_t>(x - x0)] == 0 && row[x] < cut_i) {
                    blank = false;
                    break;
                }
            }
        }
        if (blank) {
            if (run_start < 0) {
                run_start = y;
            }
        } else {
            if (run_start >= 0) {
                const int len = y - run_start;
                if (len > best_len) {
                    best_len = len;
                    best_start = run_start;
                }
                run_start = -1;
            }
        }
    }
    return best_start < 0 ? -1 : best_start + best_len / 2;
}

HeaderCut cut_system_header(const Gray& gray, const SystemCore& system, const SystemHeader& header,
                            std::vector<common::Rect>& boxes, const common::Rect& content,
                            double cut, const SkeletonThresholds& thresholds,
                            SkeletonResult& result) {
    HeaderCut out;
    int staff_row_count = 0;
    for (const SystemRow& row : system.rows) {
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            ++staff_row_count;
        }
    }
    // 单 staff 行：整格按 header 切线左移（旧行为）。
    // 多 staff 行：逐行按各自 header 切线（谱+调、拍号各自右缘），不要求行间对齐。
    out.row_cut_x.assign(system.rows.size(), 0);
    // 80% 行覆盖率按本系统实际 x 范围算（boxes 的并集，夹在 content 内）：短 last-system 只占
    // 页面一部分，用整页 content 宽度会让「贯穿本系统」的残墨行达不到 80%，safe_header_cut
    // 于是认为每列都有墨而放弃切线。
    int band_x0 = content.x;
    int band_x1 = content.x1();
    if (!boxes.empty()) {
        int x0 = boxes.front().x;
        int x1 = boxes.front().x1();
        for (const common::Rect& box : boxes) {
            x0 = std::min(x0, box.x);
            x1 = std::max(x1, box.x1());
        }
        band_x0 = std::clamp(x0, content.x, content.x1());
        band_x1 = std::clamp(x1, content.x, content.x1());
    }
    const auto safe_cut = [&](int proposal, int band_top, int band_bottom,
                              const std::vector<float>& band_lines) {
        if (proposal <= 0) {
            return 0;
        }
        const int content_margin = static_cast<int>(std::lround(2.5 * system.deg));
        const int scan_top = std::max(0, band_top - content_margin);
        const int scan_bottom = std::min(gray.height, band_bottom + content_margin);
        const int max_back = std::max(40, static_cast<int>(std::lround(3.0 * system.deg)));
        // 行线中心来自估计值，真实谱线墨迹可能偏 1–2px 且有线宽/抗锯齿；safe_header_cut 只按
        // band_lines±2 抹线，会漏掉贯穿整行的残墨，使扫描范围内每一列都“有墨”而返回 0
        // （多 staff 底行因此完全不切）。与 ink_band 的 erase_wide_rows 同源：在 content 宽度上
        // 墨迹覆盖 ≥80% 的行按谱线处理，再把其 y 加入抹线列表。
        std::vector<float> masked_lines = band_lines;
        const int wide_x0 = std::clamp(band_x0, 0, gray.width);
        const int wide_x1 = std::clamp(band_x1, 0, gray.width);
        const int wide_width = wide_x1 - wide_x0;
        if (wide_width > 0) {
            for (int y = scan_top; y < scan_bottom; ++y) {
                int dark = 0;
                for (int x = wide_x0; x < wide_x1; ++x) {
                    if (static_cast<double>(gray.at(x, y)) < cut) {
                        ++dark;
                    }
                }
                if (dark * 5 >= wide_width * 4) {
                    masked_lines.push_back(static_cast<float>(y));
                }
            }
        }
        return safe_header_cut(gray, proposal, content.x, scan_top, scan_bottom, cut, masked_lines,
                               max_back);
    };
    if (staff_row_count > 1) {
        for (std::size_t row_index = 0; row_index < system.rows.size(); ++row_index) {
            if (system.rows[row_index].kind != RowKind::kStaff ||
                system.rows[row_index].lines.size() < 2) {
                continue;
            }
            const RowHeader* row_header = nullptr;
            for (const RowHeader& candidate : header.rows) {
                if (candidate.row_index == static_cast<int>(row_index)) {
                    row_header = &candidate;
                    break;
                }
            }
            if (row_header == nullptr) {
                continue;
            }
            const std::vector<float>& lines = system.rows[row_index].lines;
            const int band_top = static_cast<int>(std::lround(lines.front()));
            const int band_bottom = static_cast<int>(std::lround(lines.back())) + 1;
            out.row_cut_x[row_index] =
                safe_cut(row_header->header_right, band_top, band_bottom, lines);
            out.header_clipped = out.header_clipped || out.row_cut_x[row_index] > 0;
        }
    } else if (header.max_header_right() > 0 && !system.staff_lines.empty()) {
        const int band_top = static_cast<int>(system.staff_lines.front());
        const int band_bottom = system.tab_lines.empty()
                                    ? static_cast<int>(system.staff_lines.back()) + 1
                                    : static_cast<int>(system.tab_lines.back()) + 1;
        std::vector<float> line_ys = system.staff_lines;
        line_ys.insert(line_ys.end(), system.tab_lines.begin(), system.tab_lines.end());
        // 整格切线不能越过谱号/调号/拍号字形右缘：header_right 的串并兜底可能把首音
        // 字形算进 header，直接按它找空白列会切进内容（含首 TAB 品数）。
        int glyph_right = 0;
        int string_right = 0;
        for (const RowHeader& row : header.rows) {
            glyph_right =
                std::max({glyph_right, row.clef_box.x1(), row.key_box.x1(), row.time_box.x1()});
            // 左侧字形串右缘：V 上调号/拍号常识别不出字形框；只用于下面的 staff 行回退切线。
            string_right = std::max(string_right, row.header_string_right);
        }
        // end_pad 与 meta.cpp 的 header_right proposal 同源，避免配置改动后下刀位置与 proposal
        // 分叉。
        const int end_pad =
            static_cast<int>(std::lround(thresholds.header.end_pad_deg * system.deg));
        const int header_right_proposal =
            glyph_right > 0
                ? std::min(header.max_header_right(), glyph_right + std::max(1, end_pad))
                : header.max_header_right();
        const int header_right = safe_cut(header_right_proposal, band_top, band_bottom, line_ys);
        if (header_right > 0) {
            const int min_width_px =
                static_cast<int>(std::lround(thresholds.split.min_measure_width_deg * system.deg));
            out.header_clipped = clip_header(boxes, header_right, min_width_px);
        }
        if (!out.header_clipped) {
            // 整格切线被 TAB 带的 TAB 字样/首音数字挡住时，退回只切 staff 行：
            // 谱号/调号/拍号只在 staff 带里，TAB 行保持原样（下游按行裁片）。
            const int staff_top = static_cast<int>(std::lround(system.staff_lines.front()));
            const int staff_bottom = static_cast<int>(std::lround(system.staff_lines.back())) + 1;
            const int max_back = std::max(40, static_cast<int>(std::lround(3.0 * system.deg)));
            // staff 行回退切线：提案可放宽到左侧 header 字形串右缘（含未识别的调号/拍号），
            // safe_header_cut 仍只落在空白列；TAB 行不动，所以不会切到首 TAB 品数。
            const int staff_proposal =
                string_right > 0 ? string_right + std::max(1, end_pad) : header_right_proposal;
            const int staff_cut = safe_header_cut(gray, staff_proposal, content.x, staff_top,
                                                  staff_bottom, cut, system.staff_lines, max_back);
            const int box_left = boxes.empty() ? 0 : boxes.front().x;
            for (std::size_t row_index = 0; staff_cut > box_left && row_index < system.rows.size();
                 ++row_index) {
                if (system.rows[row_index].kind == RowKind::kStaff &&
                    system.rows[row_index].lines.size() >= 2) {
                    if (staff_cut > out.row_cut_x[row_index]) {
                        out.row_cut_x[row_index] = staff_cut;
                        out.header_clipped = true;
                    }
                    break;
                }
            }
            if (!out.header_clipped) {
                add_warning(result, "header_cut_unsafe",
                            "no ink-free column for header clip; header kept in first cell",
                            std::nullopt);
            }
        }
    }
    return out;
}

void apply_row_headers(std::vector<SystemRow>& rows, const SystemHeader& header) {
    for (std::size_t row_index = 0; row_index < rows.size(); ++row_index) {
        SystemRow& layout_row = rows[row_index];
        if (layout_row.kind != RowKind::kStaff) {
            continue;
        }
        for (const RowHeader& row_header : header.rows) {
            if (row_header.row_index != static_cast<int>(row_index)) {
                continue;
            }
            layout_row.clef = row_header.clef;
            layout_row.clef_explicit = row_header.clef_explicit;
            layout_row.key_fifths = row_header.key_fifths;
            layout_row.key_explicit = row_header.key_explicit;
            layout_row.beats = row_header.beats;
            layout_row.beat_type = row_header.beat_type;
            layout_row.time_explicit = row_header.time_explicit;
            layout_row.clef_key_right = row_header.clef_key_right;
            layout_row.time_right = row_header.time_right;
            layout_row.header_right = row_header.header_right;
            break;
        }
    }
}

} // namespace aiaomr::skeleton::detail
