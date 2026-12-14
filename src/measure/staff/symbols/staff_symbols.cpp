#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include "../../audit/row_frame.hpp"
#include "../../internal.hpp"
#include "../head/head_scan.hpp"
#include "../staff_grid.hpp"
#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

#include <opencv2/core.hpp>

// measure/staff：符头先于符干。符头只允许线上/线间；符干只在已检出符头的上下搜索。
// 本文件只做 read_staff_symbols 编排：预处理在 symbols/ink，符头候选后处理在
// symbols/heads，符干/梁/符尾/临时记号/附点在 symbols/stems_marks，
// 多行系统合并在 symbols/merge。

namespace aiaomr::measure {

Result<StaffSymbols> read_staff_symbols(const skeleton::MeasureCrop& crop,
                                        const StaffSymbolOptions& options) {
    common::Image staff_scratch;
    const common::Image& image = detail::staff_input(crop, staff_scratch);
    if (image.empty()) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: empty crop image");
    }
    // score_split_no_blank 兜底：staff/TAB 间找不到整行空白时 skeleton 不给子裁片，
    // staff_input 会退回含 staff+TAB 两行的整格图；TAB 弦线/数字会把符头模板扫描压成
    // 0 候选（整格 heads=0 或只剩 1）。按已知 tab_lines 切出
    // staff 带再读符号；row 多行系统路径不受影响（staff_local_box 已给出）。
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
    // 多行系统（>1 个可读 staff 行，如 staff+staff）：逐 staff 行读符号，再把框换算回
    // crop.image 坐标合并。行可用性只看 rows[].local_box / row.image：keep=false 时
    // row.image 为空，按 local_box 从 crop.image 现裁；单 staff 行仍走 staff_input 帧。
    if (detail::count_symbol_staff_rows(crop) > 1) {
        return detail::staff::merge_staff_rows(crop, options);
    }
    if (crop.staff_lines.size() < 2) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "measure/staff: need at least 2 staff lines");
    }

    const double deg = crop.deg;
    StaffSymbols result;
    result.index = crop.index;
    const detail::staff::StaffInk ink =
        detail::staff::prepare_staff_ink(crop, *staff_image, deg, options, result);
    const cv::Mat& ink_float = ink.ink_float;
    const cv::Mat& ink_full = ink.ink_full;
    const cv::Mat& ring_exemption = ink.ring_exemption;

    // 旧版路线：椭圆模板 NCC 扫描；不擦谱线，不做连通域分割。
    detail::headscan::HeadScanStats scan_stats;
    detail::headscan::HeadScanScratch scan_scratch;
    const std::vector<detail::headscan::RawNoteHead> raw =
        detail::headscan::find_template_noteheads(ink_float, ink_full, deg, crop.staff_lines,
                                                  options.noteheads, &scan_stats, &scan_scratch,
                                                  &ring_exemption);
    result.timings.prefilter = scan_stats.prefilter_ms;
    result.timings.template_solid = scan_stats.solid_ms;
    result.timings.template_hollow_small = scan_stats.hollow_small_ms;
    result.timings.template_hollow_large = scan_stats.hollow_large_ms;
    result.timings.candidates = scan_stats.candidates_ms;
    result.counts.thresholded = scan_stats.thresholded;
    result.counts.local_max = scan_stats.local_max;
    result.counts.verified = scan_stats.verified;
    result.counts.hollow_checked = scan_stats.hollow_checked;
    const auto t_post_start = std::chrono::steady_clock::now();
    // 线/间位置网格：五线内用真实线坐标，五线外用边缘间距外推（见 staff_grid）。
    const detail::staff::NoteGrid grid =
        detail::staff::build_note_grid(crop.staff_lines, deg, staff_image->height);
    if (grid.y.empty()) {
        return result;
    }
    result.noteheads =
        detail::staff::refine_noteheads(crop, deg, ink_full, raw, grid, options, result);
    result.timings.postprocess =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_post_start)
            .count();

    detail::staff::read_stems_and_marks(crop, deg, options, ink, result);
    return result;
}

} // namespace aiaomr::measure
