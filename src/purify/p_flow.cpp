#include "p_flow.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "deskew/estimate.hpp"
#include "deskew/rotate.hpp"
#include "internal/image_ops.hpp"
#include "internal/page_ops.hpp"
#include "normalize/color.hpp"
#include "normalize/denoise.hpp"
#include "normalize/orientation.hpp"
#include "page_finalize.hpp"
#include "system/apply.hpp"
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
    // 只有 dark >= min_run 的行才可能成为 5 线组候选（最长 run ≤ dark）：先整页逐行计数
    // （count_dark_rows：SSE2 算 gray < threshold，gray == threshold 的稀疏边界像素用
    // luma_rgb 复核，与原逐像素谓词一致），再只对约 2% 的候选行做最长 run 扫描。
    const std::vector<int> row_dark = detail::count_dark_rows(image, gray, threshold);
    // 与旧 scan_row 相同的暗像素判定；只判该行是否存在 >= min_run 的连续暗 run。
    const auto row_qualifies = [&](int row) {
        const uint8_t* gray_row = gray.pixels.data() + gray.index(0, row);
        const uint8_t* data = image.row(row);
        int run = 0;
        for (int x = 0; x < width; ++x) {
            const int value = gray_row[x];
            bool is_dark = value < threshold;
            if (!is_dark && value == threshold) {
                const uint8_t* pixel = data + static_cast<std::size_t>(x) * channels;
                is_dark = common::luma_rgb(pixel, channels) < threshold;
            }
            if (is_dark) {
                if (++run >= min_run) {
                    return true;
                }
            } else {
                run = 0;
            }
        }
        return false;
    };
    std::vector<int> centers;
    int y = 0;
    while (y < height) {
        if (row_dark[static_cast<std::size_t>(y)] < min_run || !row_qualifies(y)) {
            ++y;
            continue;
        }
        int end_row = y;
        long long weight = row_dark[static_cast<std::size_t>(y)];
        long long weighted_sum = weight * y;
        while (end_row + 1 < height) {
            const int next = end_row + 1;
            const int next_dark = row_dark[static_cast<std::size_t>(next)];
            if (next_dark < min_run || !row_qualifies(next)) {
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
        gaps.push_back(centers[index] - centers[index - 1]);
    }
    // 不能先把大间距（系统之间）过滤掉：纯 staff 页每个 system 都是等距 5 线组，
    // 过滤后前后 system 的 5 线组会被拼成一条 20+ 线的假组，反而一个 5 线组都认不出。
    // 把全部相邻间距保留下来，用范围检查作为组边界（有 TAB 时原有 45px TAB 间距仍靠
    // 等距容差断开，结果不变）。
    if (gaps.size() < 3) {
        return false;
    }
    // 连续等距 gap 段 → 线组（4–6 线）。staff 取 5 线组线距中位。
    std::vector<int> staff_spacings;
    std::vector<int> tab_spacings;
    std::size_t index = 0;
    while (index < gaps.size()) {
        if (gaps[index] < 6 || gaps[index] > 90) {
            ++index;
            continue;
        }
        std::size_t end = index + 1;
        long long sum = gaps[index];
        while (end < gaps.size()) {
            if (gaps[end] < 6 || gaps[end] > 90) {
                break;
            }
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

bool measure_page_geometry(const common::Image& image, PPageGeometry* out, GrayImage* full_gray) {
    // 多阈值/多尺度重试一次；合法 P 图尽量测出，仍失败则返回 false（调用方报错，不输出巨页）。
    // 同一尺寸的灰度只转一次，各阈值（以及半尺寸重试）复用同一份。
    GrayImage gray = detail::to_gray(image);
    bool measured = false;
    for (const int threshold : kGeometryThresholds) {
        if (measure_page_geometry_once(image, gray, threshold, out)) {
            measured = true;
            break;
        }
    }
    if (!measured && std::min(image.width, image.height) > 512) {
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
                measured = true;
                break;
            }
        }
    }
    // 全尺寸灰度交给调用方：未缩放/未去噪时它与 working 是同一份像素，可复用给去斜与内容框。
    if (measured && full_gray != nullptr) {
        *full_gray = std::move(gray);
    }
    return measured;
}

Result<PurifiedPage> process_clean_page(common::Image frame, const PurifyOptions& options,
                                        std::vector<PurifyWarning>& warnings,
                                        std::vector<PurifyScaleEvent>* scale_events,
                                        int frame_index) {
    auto oriented = detail::orient(std::move(frame));
    if (!oriented) {
        return oriented.error();
    }
    common::Image normalized = oriented.take();
    // 页面内直接几何测量：source_deg = staff 5 线组线距中位；tab_band_ratio 仅诊断。
    // P 允许 20–30deg；低于 20 放大到 20，高于 30 缩小到 30，区间内保持原尺度。
    PPageGeometry geometry;
    GrayImage page_gray;
    bool measured = measure_page_geometry(normalized, &geometry, &page_gray);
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
            GrayImage rotated_gray;
            if (!measure_page_geometry(rotated.value(), &rotated_geometry, &rotated_gray)) {
                continue;
            }
            normalized = rotated.take();
            geometry = rotated_geometry;
            page_gray = std::move(rotated_gray);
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
        page_gray = GrayImage{}; // 像素已变，几何灰度不再对应 working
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
        page_gray = GrayImage{};
    }
    // 去斜在整页上做；内容框检测、物理上限（page_max_side）与裁白边交给共享 finalize_page，
    // P/V 的页面收口是同一份代码。
    // 几何回退时已把 oriented 页转正并重测，这里不再估角/二次旋转。
    if (options.enable_deskew && !deskewed_before_measure) {
        // 未缩放/未去噪时几何已算过 working 的灰度；缩放/去噪后按 working 重算。
        // 估角只吃缩略图，整页灰度留给 finalize 的内容框检测复用。
        if (page_gray.empty()) {
            page_gray = detail::to_gray(working);
        }
        auto estimated = detail::estimate_skew_deg_from_gray(page_gray, kSkewSearchDeg);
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
            page_gray = GrayImage{};
        }
    }
    return finalize_page(std::move(working), Mask{}, {}, {}, frame_source_id(0), options, warnings,
                         page_gray.empty() ? nullptr : &page_gray);
}

} // namespace

Result<void> append_clean_page(PurifiedSet& sink, common::Image frame,
                               const PurifyOptions& options, const common::RowPlan& plan) {
    const std::size_t index = static_cast<std::size_t>(sink.report.input_frames);
    auto page = process_clean_page(std::move(frame), options, sink.report.warnings,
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
    int next_index = static_cast<int>(sink.systems.size()) + 1;
    if (auto recognized =
            recognize_page(purified, plan, options, next_index, sink.report.warnings,
                           sink.systems);
        !recognized) {
        return recognized;
    }
    sink.report.cls = PurifyClass::kP;
    sink.report.input_frames = static_cast<int>(index) + 1;
    sink.pages.push_back(std::move(purified));
    sink.report.output_pages = static_cast<int>(sink.pages.size());
    return {};
}

Result<PurifiedSet> purify_pages(std::span<const common::Image> frames,
                                 const PurifyOptions& options, const common::RowPlan& plan) {
    PurifiedSet set;
    set.report.cls = PurifyClass::kP;
    const int max_pages = effective_max_pages(options.max_pages);
    bool truncated = false;
    for (std::size_t index = 0; index < frames.size(); ++index) {
        if (static_cast<int>(set.pages.size()) >= max_pages) {
            truncated = true;
            break;
        }
        // 与 V/S 同口径：非法帧跳过并记 frame_invalid，不让一帧坏数据丢掉整批已成功的页。
        if (auto valid = common::validate_image(frames[index]); !valid) {
            add_warning(set.report.warnings, "frame_invalid",
                        "invalid frame " + std::to_string(index) +
                            " skipped: " + valid.error().message,
                        std::nullopt);
            ++set.report.dropped_frames;
            continue;
        }
        auto appended = append_clean_page(set, frames[index], options, plan);
        if (!appended) {
            return appended.error();
        }
    }
    if (truncated) {
        add_warning(set.report.warnings, "max_pages_exceeded",
                    "output pages reached max_pages=" + std::to_string(max_pages) +
                        "; remaining input frames not processed",
                    std::nullopt);
    }
    if (!frames.empty() && set.pages.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no valid frame produced a page");
    }
    set.report.input_frames = static_cast<int>(frames.size());
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

} // namespace aiaomr::purify::detail
