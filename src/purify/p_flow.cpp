#include "p_flow.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "deskew/estimate.hpp"
#include "deskew/rotate.hpp"
#include "internal/image_ops.hpp"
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

// 页内几何的灰度阈值梯；几何失败后的回退估角复用同一组阈值（从高到低：先取墨迹更全的）。
constexpr int kGeometryThresholds[] = {150, 170, 190, 205, 215};

// task-86：P 页面内直接几何测量（不依赖 recognition 的页级估计、不做行投影 deg 猜测的
// 单点估计）：多阈值/多尺度检测水平线组，staff=5 线组等距线距中位，TAB=4–6 线组仅作诊断。
struct PPageGeometry {
    double staff_spacing_px{0.0};
    double tab_band_ratio{0.0};
    int staff_groups{0};
    int tab_groups{0};
};

bool measure_page_geometry_once(const common::Image& image, const GrayImage& gray, int threshold,
                                PPageGeometry* out) {
    const int channels = image.channels;
    const int width = image.width;
    const int height = image.height;
    if (width < 64 || height < 64) {
        return false;
    }
    const int min_run = std::max(8, width / 4);
    std::vector<int> centers;
    // 逐像素 luma_rgb 的加权除法会挡住向量化；扫描共享的 RGB2GRAY 结果，只在
    // gray == threshold 的边界像素上用 luma_rgb 复核。随仓 OpenCV 4.10 RGB2GRAY 与
    // luma_rgb 在 8-bit RGB 上逐像素最多差 1（cv ≥ luma；2^24 组合已穷举），故暗像素
    // 判定与原式逐像素一致。
    const auto scan_row = [&](int row, int* dark_out) {
        const uint8_t* gray_row = gray.pixels.data() + gray.index(0, row);
        const uint8_t* data = image.row(row);
        int run = 0;
        int longest = 0;
        int dark = 0;
        for (int x = 0; x < width; ++x) {
            const int value = gray_row[x];
            bool is_dark = value < threshold;
            if (!is_dark && value == threshold) {
                const uint8_t* pixel = data + static_cast<std::size_t>(x) * channels;
                is_dark = common::luma_rgb(pixel, channels) < threshold;
            }
            if (is_dark) {
                ++dark;
                ++run;
                if (run > longest) {
                    longest = run;
                }
            } else {
                run = 0;
            }
        }
        *dark_out = dark;
        return longest >= min_run;
    };
    int y = 0;
    while (y < height) {
        int dark = 0;
        if (!scan_row(y, &dark)) {
            ++y;
            continue;
        }
        int end_row = y;
        long long weight = dark;
        long long weighted_sum = static_cast<long long>(dark) * y;
        while (end_row + 1 < height) {
            int next_dark = 0;
            if (!scan_row(end_row + 1, &next_dark)) {
                break;
            }
            ++end_row;
            weight += next_dark;
            weighted_sum += static_cast<long long>(next_dark) * end_row;
        }
        centers.push_back(static_cast<int>(weighted_sum / std::max<long long>(1, weight)));
        y = end_row + 1;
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
            static_cast<double>(tab_spacing * 4) / out->staff_spacing_px; // TAB 4 弦带高/线距
    }
    return out->staff_spacing_px > 0.0;
}

bool measure_page_geometry(const common::Image& image, PPageGeometry* out) {
    // 多阈值/多尺度重试一次；合法 P 图尽量测出，仍失败则返回 false（调用方报错，不输出巨页）。
    // 同一尺寸的灰度只转一次，各阈值（以及半尺寸重试）复用同一份。
    const GrayImage gray = detail::to_gray(image);
    for (const int threshold : kGeometryThresholds) {
        if (measure_page_geometry_once(image, gray, threshold, out)) {
            return true;
        }
    }
    if (std::min(image.width, image.height) > 512) {
        const common::Image half =
            detail::resize_rgb(image, std::max(1, image.width / 2), std::max(1, image.height / 2));
        const GrayImage half_gray = detail::to_gray(half);
        for (const int threshold : kGeometryThresholds) {
            PPageGeometry half_geometry;
            if (measure_page_geometry_once(half, half_gray, threshold, &half_geometry)) {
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

Result<PurifiedPage> process_clean_page(const common::Image& frame, const PurifyOptions& options,
                                        std::vector<PurifyWarning>& warnings,
                                        std::vector<PurifyScaleEvent>* scale_events,
                                        int frame_index) {
    auto oriented = detail::orient(frame);
    if (!oriented) {
        return oriented.error();
    }
    common::Image normalized = oriented.take();
    // 页面内直接几何测量：source_deg = staff 5 线组线距中位；tab_band_ratio 仅诊断。
    // P 允许 20–30deg；低于 20 放大到 20，高于 30 缩小到 30，区间内保持原尺度。
    PPageGeometry geometry;
    bool measured = measure_page_geometry(normalized, &geometry);
    bool deskewed_before_measure = false;
    if (!measured && options.enable_deskew) {
        // 几何靠水平长暗 run 找 5 线组；整页倾斜（如 ±2°）会先断掉 run。只在已测不到几何且
        // 启用去斜时回退：多阈值估角→转正→重测。正常可测页不进入本分支，原有
        // “先测量→后去斜”的顺序与输出不变。min_deskew_deg 是正常页的噪声门，不挡恢复；
        // max_deskew_deg 仍生效（超过上限不转，保留几何错误）。
        auto candidates =
            detail::estimate_skew_candidates(normalized, kSkewSearchDeg, kFallbackSkewThresholds);
        if (!candidates) {
            return candidates.error();
        }
        const double max_skew_deg = std::fabs(options.max_deskew_deg);
        for (const double angle : candidates.value()) {
            if (std::fabs(angle) > max_skew_deg) {
                continue;
            }
            auto rotated = detail::rotate_to_level(normalized, angle);
            if (!rotated) {
                return rotated.error();
            }
            PPageGeometry rotated_geometry;
            if (!measure_page_geometry(rotated.value(), &rotated_geometry)) {
                continue;
            }
            normalized = rotated.take();
            geometry = rotated_geometry;
            measured = true;
            deskewed_before_measure = true;
            break;
        }
    }
    if (!measured) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "p_staff_spacing_unmeasurable: staff 5-line group not found after multi-threshold/"
            "multi-scale retry; page kept unscaled would be unsafe, aborting P page");
    }
    const double source_deg = geometry.staff_spacing_px;
    if (source_deg < kMinMeasurableStaffSpacingPx) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "p_staff_spacing_unmeasurable: measured staff spacing=" +
                                      std::to_string(source_deg) + "px < 5px");
    }
    const double min_deg = options.min_staff_spacing_px;
    const double max_deg = options.max_staff_spacing_px;
    double target_deg = source_deg;
    if (min_deg > 0.0 && source_deg < min_deg) {
        target_deg = min_deg;
    } else if (max_deg > 0.0 && source_deg > max_deg) {
        target_deg = max_deg;
    }
    const int physical_side = effective_page_max_side(options);
    const int source_longest = std::max(normalized.width, normalized.height);
    double scale = target_deg / source_deg;
    if (physical_side > 0 && source_longest > 0) {
        scale = std::min(scale, static_cast<double>(physical_side) / source_longest);
    }
    const bool scaled = std::abs(scale - 1.0) > 0.001;
    common::Image working;
    if (scaled && source_longest > 0) {
        const int width = std::max(1, static_cast<int>(std::lround(normalized.width * scale)));
        const int height = std::max(1, static_cast<int>(std::lround(normalized.height * scale)));
        working = detail::resize_rgb(normalized, width, height);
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
                    "P scale normalized: source_deg=" + std::to_string(source_deg).substr(0, 5) +
                        " target_deg=" + std::to_string(target_deg).substr(0, 5) +
                        " scale=" + std::to_string(scale).substr(0, 5),
                    std::nullopt);
    } else {
        // 未缩放时 normalized 不再使用：直接接管，避免整页 RGB 再拷贝一次。
        working = std::move(normalized);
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
    // 去斜在整页上做；内容框检测、物理上限（page_max_side）与裁白边交给共享 finalize_page，
    // P/V 的页面收口是同一份代码。
    // 几何回退时已把 oriented 页转正并重测，这里不再估角/二次旋转。
    if (options.enable_deskew && !deskewed_before_measure) {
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
                        std::nullopt);
        } else if (std::fabs(angle) > min_skew_deg) {
            auto rotated = detail::rotate_to_level(working, angle);
            if (!rotated) {
                return rotated.error();
            }
            working = rotated.take();
        }
    }
    return finalize_page(std::move(working), Mask{}, {}, {}, frame_source_id(0), options, warnings);
}

} // namespace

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
        return common::make_error(common::ErrorCode::kPurifyFailed, "page too small after purify");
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

} // namespace aiaomr::purify::detail
