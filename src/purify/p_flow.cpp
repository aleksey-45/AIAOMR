#include "p_flow.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "crop/content_box.hpp"
#include "deskew/estimate.hpp"
#include "deskew/rotate.hpp"
#include "internal/image_ops.hpp"
#include "internal/page_ops.hpp"
#include "normalize/color.hpp"
#include "normalize/denoise.hpp"
#include "normalize/orientation.hpp"
#include "page_finalize.hpp"
#include "warnings.hpp"

namespace aiaomr::purify::detail {
namespace {

// P 与 V/S 共用 PurifyOptions 的 staff 间距上下界；P 在页内实测后落到该区间。
// 低于此线距（px）视为测错/不可用：5px 的五线已无法可靠读符头。
constexpr double kMinMeasurableStaffSpacingPx = 5.0;

// task-86：P 页面内直接几何测量（不依赖 recognition 的页级估计、不做行投影 deg 猜测的
// 单点估计）：多阈值/多尺度检测水平线组，staff=5 线组等距线距中位，TAB=4–6 线组仅作诊断。
struct PPageGeometry {
    double staff_spacing_px{0.0};
    double tab_band_ratio{0.0};
    int staff_groups{0};
    int tab_groups{0};
};

bool measure_page_geometry_once(const common::Image& image, double threshold_ratio,
                                PPageGeometry* out) {
    const int channels = image.channels;
    const int width = image.width;
    const int height = image.height;
    if (width < 64 || height < 64) {
        return false;
    }
    const int min_run = std::max(8, width / 4);
    std::vector<int> centers;
    int y = 0;
    const auto row_is_line = [&](int row) {
        const uint8_t* data = image.row(row);
        int run = 0;
        int longest = 0;
        for (int x = 0; x < width; ++x) {
            const uint8_t* pixel = data + static_cast<std::size_t>(x) * channels;
            const int luminance = channels >= 3
                                      ? (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000
                                      : pixel[0];
            if (static_cast<double>(luminance) < threshold_ratio) {
                ++run;
                longest = std::max(longest, run);
            } else {
                run = 0;
            }
        }
        return longest >= min_run;
    };
    while (y < height) {
        if (!row_is_line(y)) {
            ++y;
            continue;
        }
        int end_row = y;
        long long weight = 0;
        long long weighted_sum = 0;
        while (end_row < height && row_is_line(end_row)) {
            const uint8_t* data = image.row(end_row);
            int dark = 0;
            for (int x = 0; x < width; ++x) {
                const uint8_t* pixel = data + static_cast<std::size_t>(x) * channels;
                const int luminance = channels >= 3
                                          ? (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000
                                          : pixel[0];
                dark += static_cast<double>(luminance) < threshold_ratio ? 1 : 0;
            }
            weight += dark;
            weighted_sum += static_cast<long long>(dark) * end_row;
            ++end_row;
        }
        centers.push_back(
            static_cast<int>(weighted_sum / std::max<long long>(1, weight)));
        y = end_row;
    }
    if (centers.size() < 4) {
        return false;
    }
    std::vector<int> gaps;
    gaps.reserve(centers.size() - 1);
    for (std::size_t index = 1; index < centers.size(); ++index) {
        const int gap = centers[index] - centers[index - 1];
        if (gap >= 6 && gap <= 90) {
            gaps.push_back(gap);
        }
    }
    if (gaps.size() < 3) {
        return false;
    }
    // 连续等距 gap 段 → 线组（4–6 线）。staff 取 5 线组线距中位。
    std::vector<int> staff_spacings;
    std::vector<int> tab_spacings;
    std::size_t index = 0;
    while (index < gaps.size()) {
        std::size_t end = index + 1;
        long long sum = gaps[index];
        while (end < gaps.size()) {
            const double median = static_cast<double>(sum) / static_cast<double>(end - index);
            if (std::abs(gaps[end] - median) > 1.5) {
                break;
            }
            sum += gaps[end];
            ++end;
        }
        const int lines = static_cast<int>(end - index) + 1;
        const int spacing = static_cast<int>(
            std::lround(static_cast<double>(sum) / static_cast<double>(end - index)));
        if (lines == 5) {
            staff_spacings.push_back(spacing);
        } else if (lines >= 4 && lines <= 6) {
            tab_spacings.push_back(spacing);
        }
        index = end;
    }
    if (staff_spacings.empty()) {
        return false;
    }
    std::sort(staff_spacings.begin(), staff_spacings.end());
    out->staff_spacing_px = static_cast<double>(staff_spacings[staff_spacings.size() / 2]);
    out->staff_groups = static_cast<int>(staff_spacings.size());
    out->tab_groups = static_cast<int>(tab_spacings.size());
    if (!tab_spacings.empty() && out->staff_spacing_px > 0.0) {
        std::sort(tab_spacings.begin(), tab_spacings.end());
        const int tab_spacing = tab_spacings[tab_spacings.size() / 2];
        out->tab_band_ratio =
            static_cast<double>(tab_spacing * 4) / out->staff_spacing_px;   // TAB 4 弦带高/线距
    }
    return out->staff_spacing_px > 0.0;
}

bool measure_page_geometry(const common::Image& image, PPageGeometry* out) {
    // 多阈值/多尺度重试一次；合法 P 图尽量测出，仍失败则返回 false（调用方报错，不输出巨页）。
    std::vector<double> thresholds{150.0, 170.0, 190.0, 205.0, 215.0};
    for (const double threshold : thresholds) {
        if (measure_page_geometry_once(image, threshold, out)) {
            return true;
        }
    }
    if (std::min(image.width, image.height) > 512) {
        const common::Image half = detail::resize_rgb(
            image, std::max(1, image.width / 2), std::max(1, image.height / 2));
        for (const double threshold : thresholds) {
            PPageGeometry half_geometry;
            if (measure_page_geometry_once(half, threshold, &half_geometry)) {
                out->staff_spacing_px = half_geometry.staff_spacing_px * 2.0;
                out->tab_band_ratio = half_geometry.tab_band_ratio;
                out->staff_groups = half_geometry.staff_groups;
                out->tab_groups = half_geometry.tab_groups;
                return true;
            }
        }
    }
    return false;
}

Result<PurifiedPage> process_clean_page(const common::Image& frame,
                                        const PurifyOptions& options,
                                        std::vector<PurifyWarning>& warnings,
                                        std::vector<PurifyScaleEvent>* scale_events,
                                        int frame_index) {
    auto normalized = detail::orient(frame);
    if (!normalized) {
        return normalized.error();
    }
    // 页面内直接几何测量：source_deg = staff 5 线组线距中位；tab_band_ratio 仅诊断。
    // P 允许 20–30deg；低于 20 放大到 20，高于 30 缩小到 30，区间内保持原尺度。
    PPageGeometry geometry;
    if (!measure_page_geometry(normalized.value(), &geometry)) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "p_staff_spacing_unmeasurable: staff 5-line group not found after multi-threshold/"
            "multi-scale retry; page kept unscaled would be unsafe, aborting P page");
    }
    const double source_deg = geometry.staff_spacing_px;
    if (source_deg < kMinMeasurableStaffSpacingPx) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "p_staff_spacing_unmeasurable: measured staff spacing=" +
                std::to_string(source_deg) + "px < 5px");
    }
    const double min_deg = options.min_staff_spacing_px;
    const double max_deg = options.max_staff_spacing_px;
    // P 缩放口径：优先按实测 TAB 4 弦带高（3 个弦距）只缩不放，恢复到模板标定尺度；
    // 测不到 TAB（纯五线谱页）时回退到 deg 上下界。
    double target_deg = source_deg;
    double scale = 1.0;
    bool tab_target = false;
    if (options.target_tab_band_px > 0 && geometry.tab_band_ratio > 0.0) {
        const double tab_band_px = 0.75 * geometry.tab_band_ratio * source_deg;
        if (tab_band_px > 0.0) {
            scale = std::min(1.0, static_cast<double>(options.target_tab_band_px) / tab_band_px);
            target_deg = source_deg * scale;
            tab_target = true;
        }
    }
    if (!tab_target) {
        if (min_deg > 0.0 && source_deg < min_deg) {
            target_deg = min_deg;
        } else if (max_deg > 0.0 && source_deg > max_deg) {
            target_deg = max_deg;
        }
        scale = target_deg / source_deg;
    }
    const int physical_side = effective_page_max_side(options);
    const int source_longest = std::max(normalized.value().width, normalized.value().height);
    if (physical_side > 0 && source_longest > 0) {
        scale = std::min(scale, static_cast<double>(physical_side) / source_longest);
    }
    const bool scaled = std::abs(scale - 1.0) > 0.001;
    common::Image working;
    if (scaled && source_longest > 0) {
        const int width =
            std::max(1, static_cast<int>(std::lround(normalized.value().width * scale)));
        const int height =
            std::max(1, static_cast<int>(std::lround(normalized.value().height * scale)));
        working = detail::resize_rgb(normalized.value(), width, height);
        PurifyScaleEvent event;
        event.frame = frame_index;
        event.estimated_deg = static_cast<int>(std::lround(source_deg));
        event.target_deg = static_cast<int>(std::lround(target_deg));
        event.scale = scale;
        event.code = scale > 1.0 ? "input_upscaled" : "input_downscaled";
        if (scale_events != nullptr) {
            scale_events->push_back(std::move(event));
        }
        add_warning(warnings, "p_scale_normalized",
                    "P scale normalized: source_deg=" +
                        std::to_string(source_deg).substr(0, 5) + " target_deg=" +
                        std::to_string(target_deg).substr(0, 5) + " scale=" +
                        std::to_string(scale).substr(0, 5),
                    std::nullopt);
    } else {
        working = normalized.value();
        PurifyScaleEvent event;
        event.frame = frame_index;
        event.estimated_deg = static_cast<int>(std::lround(source_deg));
        event.target_deg = static_cast<int>(std::lround(target_deg));
        event.scale = 1.0;
        event.code = "input_scale_ok";
        if (scale_events != nullptr) {
            scale_events->push_back(std::move(event));
        }
    }
    if (options.enable_denoise) {
        detail::median_denoise(working);
    }
    auto content = detail::find_content_box(working, options.content_margin);
    if (!content) {
        return content.error();
    }
    common::Rect box = content.value();
    if (options.enable_deskew) {
        auto estimated = detail::estimate_skew_deg(working, kSkewSearchDeg);
        if (!estimated) {
            return estimated.error();
        }
        const double angle = estimated.value();
        const double min_skew_deg = std::fabs(options.min_deskew_deg);
        const double max_skew_deg = std::fabs(options.max_deskew_deg);
        if (std::fabs(angle) > max_skew_deg) {
            add_warning(warnings, "deskew_skipped",
                        "skew " + std::to_string(angle) + " deg exceeds max " +
                            std::to_string(max_skew_deg) + "; page kept unrotated",
                        box);
        } else if (std::fabs(angle) > min_skew_deg) {
            auto rotated = detail::rotate_to_level(working, angle);
            if (!rotated) {
                return rotated.error();
            }
            working = rotated.take();
            auto rotated_content = detail::find_content_box(working, options.content_margin);
            if (rotated_content) {
                box = rotated_content.value();
            } else {
                add_warning(warnings, "content_not_found",
                            "content box not found after deskew; whole page kept", std::nullopt);
                box = common::Rect{0, 0, working.width, working.height};
            }
        }
    }
    // 旋转白底扩边会让画布重新超过 page_max_side_px；这里统一再收敛一次（不二次旋转）。
    // content 与 image 同步缩放，保证两者在同一页面坐标下。
    const int max_side = effective_page_max_side(options);
    const int longest = std::max(working.width, working.height);
    if (longest > max_side) {
        const double shrink = static_cast<double>(max_side) / static_cast<double>(longest);
        const int width = std::max(1, static_cast<int>(std::lround(working.width * shrink)));
        const int height = std::max(1, static_cast<int>(std::lround(working.height * shrink)));
        box = detail::scale_rect(
            box, static_cast<double>(width) / static_cast<double>(working.width),
            static_cast<double>(height) / static_cast<double>(working.height), width, height);
        working = detail::resize_rgb(working, width, height);
        // 缩放后重算 content 更贴近输出页；失败则保留比例缩放结果。
        if (auto recalculated = detail::find_content_box(working, options.content_margin);
            recalculated) {
            box = recalculated.value();
        }
        if (box.empty()) {
            box = common::Rect{0, 0, width, height};
        }
    }
    if (box.empty()) {
        box = common::Rect{0, 0, working.width, working.height};
    }
    PurifiedPage page;
    page.image = std::move(working);
    page.content = box;
    page.source_id = frame_source_id(0);
    return page;
}

}  // namespace

Result<void> append_clean_page(PurifiedSet& sink, const common::Image& frame,
                               const PurifyOptions& options) {
    const std::size_t index = static_cast<std::size_t>(sink.report.input_frames);
    auto page = process_clean_page(frame, options, sink.report.warnings,
                                   &sink.report.input_scale_events, static_cast<int>(index));
    if (!page) {
        return page.error();
    }
    PurifiedPage purified = page.take();
    if (purified.image.width < kMinPageSidePx || purified.image.height < kMinPageSidePx) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "page too small after purify");
    }
    purified.index = static_cast<int>(sink.pages.size());
    purified.source_id = index < options.source_ids.size()
                             ? options.source_ids[index]
                             : frame_source_id(static_cast<int>(index));
    sink.report.cls = PurifyClass::kP;
    sink.report.input_frames = static_cast<int>(index) + 1;
    sink.pages.push_back(std::move(purified));
    sink.report.output_pages = static_cast<int>(sink.pages.size());
    return {};
}

Result<PurifiedSet> purify_pages(std::span<const common::Image> frames,
                                 const PurifyOptions& options) {
    PurifiedSet set;
    set.report.cls = PurifyClass::kP;
    for (std::size_t index = 0; index < frames.size(); ++index) {
        auto appended = append_clean_page(set, frames[index], options);
        if (!appended) {
            return appended.error();
        }
    }
    set.report.input_frames = static_cast<int>(frames.size());
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

}  // namespace aiaomr::purify::detail
