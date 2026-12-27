#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include "../../internal/row_frame.hpp"
#include "../../internal.hpp"
#include "../head/head_scan.hpp"
#include "../staff_grid.hpp"
#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

// measure/staff：符头先于符干。符头只允许线上/线间；符干只在已检出符头的上下搜索。
// T16：多 staff 行不再合并；read_staff_symbols 只读目标行，read_staff_rows 逐行独立读；
// read_staff_symbols_single 是单行核心（legacy 单 staff 或行子裁片）。多行跨小节弧只补
// 目标行（complete_cross_measure_connectors 在 api/cells.cpp）；其它行 T17。

namespace aiaomr::measure {

namespace detail::staff {

Result<StaffSymbols> read_staff_symbols_single(const skeleton::MeasureInput& crop,
                                               const StaffSymbolOptions& options,
                                               const common::Image* image_override) {
    common::Image staff_scratch;
    const common::Image& image =
        image_override != nullptr ? *image_override : detail::staff_input(crop, staff_scratch);
    if (image.empty()) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: empty crop image");
    }
    // score_split_no_blank 兜底：staff/TAB 间找不到整行空白时 skeleton 不给子裁片，
    // staff_input 会退回含 staff+TAB 两行的整格图；TAB 弦线/数字会把符头模板扫描压成
    // 0 候选（整格 heads=0 或只剩 1）。按已知 tab_lines 切出 staff 带再读符号。
    common::Image band_scratch;
    const common::Image* staff_image = &image;
    if (crop.staff_image.empty() && crop.staff_local_box.empty() && !crop.tab_lines.empty()) {
        int first_tab_row = image.height;
        for (const float y : crop.tab_lines) {
            first_tab_row = std::min(first_tab_row, static_cast<int>(std::lround(y)));
        }
        const int band_bottom = std::min(image.height, first_tab_row - 2);
        if (band_bottom > 8) {
            band_scratch = common::crop_region(image, common::Rect{0, 0, image.width, band_bottom});
            staff_image = &band_scratch;
        }
    }
    if (!(crop.deg > 0.0f)) {
        return common::make_error(common::ErrorCode::kMeasureFailed, "measure/staff: invalid deg");
    }
    if (crop.staff_lines.size() < 2) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: need at least 2 staff lines");
    }

    const double deg = crop.deg;
    StaffSymbols result;
    result.index = crop.index;
    detail::staff::StaffInk ink =
        detail::staff::prepare_staff_ink(crop, *staff_image, deg, options, result);
    const cv::Mat& ink_float = ink.ink_float;
    const cv::Mat& ink_full = ink.ink_full;
    const cv::Mat& ring_exemption = ink.ring_exemption;

    // 旧版路线：椭圆模板 NCC 扫描；不擦谱线，不做连通域分割。
    detail::headscan::HeadScanStats scan_stats;
    detail::headscan::HeadScanScratch scan_scratch;
    std::vector<detail::headscan::RawNoteHead> raw = detail::headscan::find_template_noteheads(
        ink_float, ink_full, ink.line_mask, deg, crop.staff_lines, options.noteheads, &scan_stats,
        &scan_scratch, &ring_exemption, crop.index, &result.decision_trace);
    if (!crop.glyph_exclusions.empty()) {
        raw.erase(std::remove_if(raw.begin(), raw.end(),
                                 [&crop](const detail::headscan::RawNoteHead& head) {
                                     const double cx = head.box.x + head.box.width / 2.0;
                                     const double cy = head.box.y + head.box.height / 2.0;
                                     for (const common::Rect& exclusion : crop.glyph_exclusions) {
                                         if (cx >= exclusion.x && cx <= exclusion.x1() &&
                                             cy >= exclusion.y && cy <= exclusion.y1()) {
                                             return true;
                                         }
                                     }
                                     return false;
                                 }),
                  raw.end());
    }
    result.timings.prefilter = scan_stats.prefilter_ms;
    result.timings.template_solid = scan_stats.solid_ms;
    result.timings.template_hollow_small = scan_stats.hollow_small_ms;
    result.timings.template_hollow_large = scan_stats.hollow_large_ms;
    result.timings.candidates = scan_stats.candidates_ms;
    result.counts.thresholded = scan_stats.thresholded;
    result.counts.local_max = scan_stats.local_max;
    result.counts.verified = scan_stats.verified;
    result.counts.hollow_checked = scan_stats.hollow_checked;
    // 白环豁免掩码只服务符头扫描（含和弦叠置重核），之后不再读取：提前释放，别让它与
    // 符干/横梁/记号阶段的临时图叠加。
    ink.ring_exemption.release();
    const auto t_post_start = std::chrono::steady_clock::now();
    // 线/间位置网格：五线内用真实线坐标，五线外用边缘间距外推（见 staff_grid）。
    const detail::staff::NoteGrid grid =
        detail::staff::build_note_grid(crop.staff_lines, deg, staff_image->height);
    if (grid.y.empty()) {
        return result;
    }
    result.noteheads = detail::staff::refine_noteheads(crop, deg, ink_full, ink_float,
                                                       ink.line_mask, raw, grid, options, result);
    result.timings.postprocess =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_post_start)
            .count();

    detail::staff::read_stems_and_marks(crop, deg, options, ink, result);
    return result;
}

Result<StaffSymbols> read_staff_symbol_row(const skeleton::MeasureInput& crop,
                                           const skeleton::MeasureRow& row, std::size_t row_index,
                                           const StaffSymbolOptions& options) {
    common::Image row_scratch;
    const common::Image& row_image = detail::row_input(crop, row, row_index, row_scratch);
    // 与单行子裁片同口径构造元数据/线位/排除区，但行图直接引用传参，不把行图深拷进
    // sub.image（多行读取每行省一份整行 RGB 拷贝）。
    skeleton::MeasureInput sub;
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
    return read_staff_symbols_single(sub, options, &row_image);
}

} // namespace detail::staff

Result<StaffSymbols> read_staff_symbols(const skeleton::MeasureInput& crop,
                                        const StaffSymbolOptions& options) {
    const auto target = detail::target_staff_row_index(crop);
    if (!target) {
        return target.error();
    }
    if (target.value() < 0) {
        // legacy 单 staff+TAB（rows 为空）：完全走旧 staff_input 路径。
        return detail::staff::read_staff_symbols_single(crop, options);
    }
    const std::size_t row_index = static_cast<std::size_t>(target.value());
    return detail::staff::read_staff_symbol_row(crop, crop.rows[row_index], row_index, options);
}

Result<std::vector<StaffRowSymbols>> read_staff_rows(const skeleton::MeasureInput& crop,
                                                     const StaffSymbolOptions& options) {
    std::vector<StaffRowSymbols> out;
    if (crop.rows.empty()) {
        auto read = detail::staff::read_staff_symbols_single(crop, options);
        if (!read) {
            return read.error();
        }
        StaffRowSymbols entry;
        entry.index = crop.index;
        entry.target = true;
        entry.symbols = read.take();
        out.push_back(std::move(entry));
        return out;
    }
    const auto target = detail::target_staff_row_index(crop);
    if (!target) {
        return target.error();
    }
    for (std::size_t row_index = 0; row_index < crop.rows.size(); ++row_index) {
        const skeleton::MeasureRow& row = crop.rows[row_index];
        if (!detail::is_symbol_staff_row(row)) {
            continue;
        }
        auto read = detail::staff::read_staff_symbol_row(crop, row, row_index, options);
        if (!read) {
            return read.error();
        }
        StaffRowSymbols entry;
        entry.index = crop.index;
        entry.row_index = row.row_index;
        entry.staff = row.staff;
        entry.track = row.track;
        entry.instrument = row.instrument;
        entry.transpose_semitones = row.transpose_semitones;
        entry.clef = row.clef;
        entry.key_fifths = row.key_fifths;
        entry.key_explicit = row.key_explicit;
        entry.target = row.target;
        entry.symbols = read.take();
        out.push_back(std::move(entry));
    }
    return out;
}

} // namespace aiaomr::measure
