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
    cv::Mat gray_float;
    gray.convertTo(gray_float, CV_32F, 1.0 / 255.0);
    ink.ink_float = 1.0 - gray_float;
    InkMasks masks = make_ink_masks(gray);
    ink.ink_full = std::move(masks.ink_full);
    ink.ink_rich = std::move(masks.ink_rich);
    // 临时记号先检出：① 后续符头检测把字形区域从白环统计豁免；② 最终只做关联。
    ink.accidental_glyphs =
        find_accidental_glyphs(ink.ink_rich, deg, crop.staff_lines, options.accidentals);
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
