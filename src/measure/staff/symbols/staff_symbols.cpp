#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include "../../internal/row_frame.hpp"
#include "../../internal.hpp"
#include "../head/head_scan.hpp"
#include "../marks/accidental_scan.hpp"
#include "../staff_common.hpp"
#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

// measure/staff：符头先于符干。符头只允许线上/线间；符干只在已检出符头的上下搜索。
// T16：多 staff 行不再合并；read_staff_symbols 只读目标行，read_staff_rows 逐行独立读；
// read_staff_symbols_single 是单行核心（legacy 单 staff 或行子裁片）。多行跨小节弧只补
// 目标行（complete_cross_measure_connectors 在 api/cells.cpp）；其它行 T17。

namespace aiaomr::measure {

namespace detail::staff {

namespace {

// 灰度化 + 拍号排除区 + 临时记号字形检测；preprocess 耗时写回 result.timings。
StaffInk prepare_staff_ink(const skeleton::MeasureInput& crop, const common::Image& staff_image,
                           double deg, const StaffSymbolOptions& options, StaffSymbols& result) {
    const auto t_pre_start = std::chrono::steady_clock::now();
    StaffInk ink;
    cv::Mat gray = to_gray(staff_image);
    // 原地求 1 - gray/255，省一张整图 float 缓冲（算术与 1.0 - gray_float 相同）。
    gray.convertTo(ink.ink_float, CV_32F, 1.0 / 255.0);
    cv::subtract(cv::Scalar(1.0), ink.ink_float, ink.ink_float);
    InkMasks masks = make_ink_masks(gray);
    ink.ink_full = std::move(masks.ink_full);
    ink.ink_rich = std::move(masks.ink_rich);
    // masks.gray 与 gray 共享底层；两者都放掉后灰度图即可在预处理早段释放（不再等到函数返回）。
    masks.gray.release();
    gray.release();
    // 临时记号与附点共用同一张去谱线字形墨图（同一 ink_rich + staff_lines）：纯谱线只擦
    // 一次；附点读未擦细加线的版本，临时记号拿独立副本再擦细加线并连通域。
    const StaffLineThickness rich_thickness =
        measure_staff_line_thickness_px(ink.ink_rich, crop.staff_lines);
    const StaffLineMaskParams rich_params = staff_line_mask_params(rich_thickness);
    {
        const cv::Mat rich_line_mask = pure_staff_line_mask(
            ink.ink_rich, crop.staff_lines, rich_params.tol_px, rich_params.max_thickness);
        ink.dot_glyph_ink = ink.ink_rich.clone();
        ink.dot_glyph_ink.setTo(0, rich_line_mask);
    }
    // 临时记号先检出：① 后续符头检测把字形区域从白环统计豁免；② 最终只做关联。
    // dot_glyph_ink 借给临时记号就地擦细加线，返回时恢复；附点之后仍读未擦版本。
    ink.accidental_glyphs = find_accidental_glyphs(ink.ink_rich, ink.dot_glyph_ink, deg,
                                                   rich_params.max_thickness, options.accidentals);
    // 拍号排除区（系统内变更字形）：从二值/浮点墨图中抹掉，避免被当成符头/符干。
    // 放在临时记号预检之后，保持预检原有输入；符干 hysteresis 回退同样使用排除后的图。
    for (const common::Rect& exclusion : crop.glyph_exclusions) {
        const int left = std::clamp(exclusion.x, 0, ink.ink_full.cols);
        const int top = std::clamp(exclusion.y, 0, ink.ink_full.rows);
        const int right = std::clamp(exclusion.x1(), 0, ink.ink_full.cols);
        const int bottom = std::clamp(exclusion.y1(), 0, ink.ink_full.rows);
        if (right <= left || bottom <= top) {
            continue;
        }
        const cv::Rect roi(left, top, right - left, bottom - top);
        ink.ink_full(roi).setTo(0);
        ink.ink_float(roi).setTo(0.0f);
        ink.ink_rich(roi).setTo(0);
    }
    // 纯谱线像素只建一次：符头白环、符尾、记号清洗共用同一张 ink_full 掩码。
    ink.line_mask = pure_staff_line_mask(ink.ink_full, crop.staff_lines);
    // 白环豁免掩码只在有临时记号字形时才需要；无字形时留空（各消费点把空图当“无豁免”），
    // 省掉每格一次整帧清零与 1B/px 常驻。
    if (!ink.accidental_glyphs.empty()) {
        ink.ring_exemption = cv::Mat::zeros(ink.ink_full.rows, ink.ink_full.cols, CV_8U);
        for (const Accidental& glyph : ink.accidental_glyphs) {
            cv::rectangle(ink.ring_exemption,
                          cv::Rect(glyph.box.x - 1, glyph.box.y - 1, glyph.box.width + 2,
                                   glyph.box.height + 2),
                          cv::Scalar(255), cv::FILLED);
        }
    }
    result.timings.preprocess =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_pre_start)
            .count();
    return ink;
}

} // namespace

NoteGrid build_note_grid(const std::vector<float>& staff_lines, double deg, int image_height) {
    NoteGrid grid;
    if (staff_lines.size() < 2) {
        return grid;
    }
    const float middle = staff_lines.size() >= 3
                             ? staff_lines[2]
                             : (staff_lines.front() + staff_lines.back()) / 2.0f;
    // 视频帧/实扫的五线间距不严格等于 deg（雨爱实测 13.5 vs deg 14）。线/间位置优先用
    // 真实五线坐标，五线外用边缘间距外推，否则谱表下方第一条加线会偏 2-3px，
    // 低音头被判 notehead_off_staff。
    const double unit_above = static_cast<double>(staff_lines[1] - staff_lines[0]);
    const double unit_below =
        static_cast<double>(staff_lines.back() - staff_lines[staff_lines.size() - 2]);
    const auto y_for_step = [&](int step) -> float {
        if (step >= 0) {
            if ((step & 1) == 0) {
                const int line_index = 2 + step / 2;
                if (line_index <= static_cast<int>(staff_lines.size()) - 1) {
                    return staff_lines[static_cast<std::size_t>(line_index)];
                }
                return static_cast<float>(
                    staff_lines.back() +
                    (line_index - (static_cast<int>(staff_lines.size()) - 1)) * unit_below);
            }
            const int lower = 2 + (step - 1) / 2;
            if (lower + 1 <= static_cast<int>(staff_lines.size()) - 1) {
                return 0.5f * (staff_lines[static_cast<std::size_t>(lower)] +
                               staff_lines[static_cast<std::size_t>(lower + 1)]);
            }
            return static_cast<float>(staff_lines.back() +
                                      (lower - (static_cast<int>(staff_lines.size()) - 1)) *
                                          unit_below +
                                      0.5 * unit_below);
        }
        const int k = -step;
        if ((k & 1) == 0) {
            const int line_index = 2 - k / 2;
            if (line_index >= 0) {
                return staff_lines[static_cast<std::size_t>(line_index)];
            }
            return static_cast<float>(staff_lines.front() + line_index * unit_above);
        }
        const int lower = 2 - (k + 1) / 2;
        if (lower >= 0) {
            return 0.5f * (staff_lines[static_cast<std::size_t>(lower)] +
                           staff_lines[static_cast<std::size_t>(lower + 1)]);
        }
        return static_cast<float>(staff_lines.front() + (lower + 0.5) * unit_above);
    };
    const double half = deg / 2.0;
    const int max_steps =
        static_cast<int>(std::ceil(
            std::max(static_cast<double>(middle), image_height - static_cast<double>(middle)) /
            half)) +
        2;
    grid.y.reserve(static_cast<std::size_t>(2 * max_steps + 1));
    grid.steps.reserve(static_cast<std::size_t>(2 * max_steps + 1));
    for (int step = -max_steps; step <= max_steps; ++step) {
        const float y = y_for_step(step);
        if (y >= 0.0f && y < static_cast<float>(image_height)) {
            grid.y.push_back(y);
            grid.steps.push_back(step);
        }
    }
    return grid;
}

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
    StaffInk ink = prepare_staff_ink(crop, *staff_image, deg, options, result);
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
    // 线/间位置网格：五线内用真实线坐标，五线外用边缘间距外推（见 build_note_grid）。
    const NoteGrid grid = build_note_grid(crop.staff_lines, deg, staff_image->height);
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
