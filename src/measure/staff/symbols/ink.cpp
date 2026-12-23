#include "internal.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../marks/accidental_scan.hpp"
#include "../staff_common.hpp"

namespace aiaomr::measure::detail::staff {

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
    // 临时记号与附点共用同一张去谱线字形墨图（同一 ink_rich + staff_lines）：纯谱线只擦
    // 一次；附点读未擦细加线的版本，临时记号拿独立副本再擦细加线并连通域。
    const StaffLineThickness rich_thickness =
        measure_staff_line_thickness_px(ink.ink_rich, crop.staff_lines);
    const StaffLineMaskParams rich_params = staff_line_mask_params(rich_thickness);
    const cv::Mat rich_line_mask = pure_staff_line_mask(
        ink.ink_rich, crop.staff_lines, rich_params.tol_px, rich_params.max_thickness);
    cv::Mat rich_glyph_ink = ink.ink_rich.clone();
    rich_glyph_ink.setTo(0, rich_line_mask);
    ink.dot_glyph_ink = rich_glyph_ink;
    // 临时记号先检出：① 后续符头检测把字形区域从白环统计豁免；② 最终只做关联。
    ink.accidental_glyphs = find_accidental_glyphs(ink.ink_rich, ink.dot_glyph_ink.clone(), deg,
                                                   rich_params.max_thickness, options.accidentals);
    // 拍号排除区（系统内变更字形）：从二值/浮点墨图中抹掉，避免被当成符头/符干。
    // 放在临时记号预检之后，保持预检原有输入；符干 hysteresis 回退同样使用排除后的图。
    for (const common::Rect& exclusion : crop.glyph_exclusions) {
        const int left = std::clamp(exclusion.x, 0, gray.cols);
        const int top = std::clamp(exclusion.y, 0, gray.rows);
        const int right = std::clamp(exclusion.x1(), 0, gray.cols);
        const int bottom = std::clamp(exclusion.y1(), 0, gray.rows);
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
    ink.ring_exemption = cv::Mat::zeros(ink.ink_full.rows, ink.ink_full.cols, CV_8U);
    for (const Accidental& glyph : ink.accidental_glyphs) {
        cv::rectangle(
            ink.ring_exemption,
            cv::Rect(glyph.box.x - 1, glyph.box.y - 1, glyph.box.width + 2, glyph.box.height + 2),
            cv::Scalar(255), cv::FILLED);
    }
    result.timings.preprocess =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_pre_start)
            .count();
    return ink;
}

} // namespace aiaomr::measure::detail::staff
