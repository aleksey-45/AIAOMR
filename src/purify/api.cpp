#include "aiaomr/purify/api.hpp"

#include <chrono>
#include <cstddef>
#include <string_view>
#include <utility>
#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "evidence/dump.hpp"
#include "p_flow.hpp"
#include "internal/input_scale.hpp"
#include "scroll_flow.hpp"
#include "system/apply.hpp"
#include "video_flow.hpp"

namespace aiaomr::purify {
namespace {

// 输入尺度下限（task-82）：抽样行投影估计谱线间距（原图像素）；失败返回 0。


// 确定性双线性放大（不引入随机数/JPEG 二次压缩）。
// 尺度死区：只有明显越界（<min-4 或 >max+4）才缩放；正常 17deg 扫描/截图不被强行放大到 20，
// 避免为低质量语料引入的缩放改变清晰输入的字形与检测。
constexpr double kStaffRescaleDeadbandPx = 4.0;

common::Image upscale_bilinear(const common::Image& input, double scale) {
    common::Image out;
    out.width = std::max(1, static_cast<int>(std::lround(input.width * scale)));
    out.height = std::max(1, static_cast<int>(std::lround(input.height * scale)));
    out.channels = input.channels;
    out.pixels.assign(out.byte_size(), 255);
    for (int y = 0; y < out.height; ++y) {
        const double source_y = (y + 0.5) / scale - 0.5;
        const int y0 = std::clamp(static_cast<int>(std::floor(source_y)), 0, input.height - 1);
        const int y1 = std::min(input.height - 1, y0 + 1);
        const double fy = std::clamp(source_y - y0, 0.0, 1.0);
        for (int x = 0; x < out.width; ++x) {
            const double source_x = (x + 0.5) / scale - 0.5;
            const int x0 = std::clamp(static_cast<int>(std::floor(source_x)), 0, input.width - 1);
            const int x1 = std::min(input.width - 1, x0 + 1);
            const double fx = std::clamp(source_x - x0, 0.0, 1.0);
            uint8_t* target = out.pixel(x, y);
            for (int channel = 0; channel < out.channels; ++channel) {
                const double c00 = input.pixel(x0, y0)[channel];
                const double c10 = input.pixel(x1, y0)[channel];
                const double c01 = input.pixel(x0, y1)[channel];
                const double c11 = input.pixel(x1, y1)[channel];
                target[channel] = static_cast<uint8_t>(std::lround(
                    (c00 * (1 - fx) + c10 * fx) * (1 - fy) + (c01 * (1 - fx) + c11 * fx) * fy));
            }
        }
    }
    return out;
}


PurifyClass to_purify_class(recognition::InputClass cls) {
    switch (cls) {
        case recognition::InputClass::kP:
            return PurifyClass::kP;
        case recognition::InputClass::kV:
            return PurifyClass::kV;
        case recognition::InputClass::kS:
            return PurifyClass::kS;
        case recognition::InputClass::kUnknown:
            return PurifyClass::kP;
    }
    return PurifyClass::kP;
}

}  // namespace

std::string_view purify_class_name(PurifyClass cls) {
    switch (cls) {
        case PurifyClass::kP:
            return "P";
        case PurifyClass::kV:
            return "V";
        case PurifyClass::kS:
            return "S";
    }
    return "P";
}

Result<PurifiedSet> purify(const common::Image& image, const recognition::ImageProfile& profile,
                           const PurifyOptions& options) {
    return purify(std::span<const common::Image>(&image, 1), profile, options);
}

Result<PurifiedSet> purify(std::span<const common::Image> frames,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options) {
    if (frames.empty()) {
        return common::make_error(common::ErrorCode::kImageInvalid, "no input frames");
    }
    const auto started = std::chrono::steady_clock::now();
    const bool p_class = to_purify_class(profile.cls) == PurifyClass::kP;
    // 顺序：先按 input_max_side 预降采样，再做尺度归一化；避免放大后又被 input_max_side
    // 二次压回。预处理结果只在确有帧被改尺寸时才接管（否则继续用原图，避免整页拷贝）。
    std::vector<common::Image> prepared_frames(frames.size());
    std::vector<bool> frame_prepared(frames.size(), false);
    bool any_prepared = false;
    std::vector<PurifyScaleEvent> scale_events;
    const int input_side = effective_input_max_side(options);
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        const common::Image& frame = frames[frame_index];
        const int longest = std::max(frame.width, frame.height);
        const bool needs_downscale = input_side > 0 && longest > input_side;
        common::Image base;
        const common::Image* working = &frame;
        if (needs_downscale) {
            base = upscale_bilinear(
                frame, static_cast<double>(input_side) / static_cast<double>(longest));
            working = &base;
        }
        if (p_class) {
            // P 的尺度归一化在 p_flow 页内完成（实测 staff 线距 → 20deg）；这里只保留
            // input_max_side 预降采样，不按 V/S 的 [min,max] 上下界重采样。
            if (needs_downscale) {
                prepared_frames[frame_index] = std::move(base);
                frame_prepared[frame_index] = true;
                any_prepared = true;
            }
            continue;
        }
        const double estimated = detail::estimate_staff_spacing_px(*working);
        PurifyScaleEvent event;
        event.frame = static_cast<int>(frame_index);
        event.estimated_deg = static_cast<int>(std::lround(estimated));
        event.target_deg = event.estimated_deg;
        event.scale = 1.0;
        if (estimated <= 0.0) {
            event.code = "input_scale_unknown";
            scale_events.push_back(std::move(event));
            if (needs_downscale) {
                prepared_frames[frame_index] = std::move(base);
                frame_prepared[frame_index] = true;
                any_prepared = true;
            }
            continue;
        }
        double target = estimated;
        if (options.min_staff_spacing_px > 0.0 &&
            estimated < options.min_staff_spacing_px - kStaffRescaleDeadbandPx) {
            target = options.min_staff_spacing_px;
        } else if (options.max_staff_spacing_px > 0.0 &&
                   estimated > options.max_staff_spacing_px + kStaffRescaleDeadbandPx) {
            target = options.max_staff_spacing_px;
        }
        double scale = target / estimated;
        if (scale > 1.0) {
            scale = std::min(scale, std::max(1.0, options.max_input_upscale));
        } else {
            scale = std::max(scale, 1.0 / std::max(1.0, options.max_input_downscale));
        }
        // 放大后长边不超过 input_max_side（否则流程内会二次重采样变糊）。
        if (scale > 1.0 && input_side > 0) {
            const int base_longest = std::max(working->width, working->height);
            if (base_longest > 0) {
                scale = std::min(scale, static_cast<double>(input_side) / base_longest);
            }
        }
        event.target_deg = static_cast<int>(std::lround(target));
        event.scale = scale;
        if (std::abs(scale - 1.0) < 0.01) {
            event.code = "input_scale_ok";
            if (needs_downscale) {
                prepared_frames[frame_index] = std::move(base);
                frame_prepared[frame_index] = true;
                any_prepared = true;
            }
        } else {
            event.code = scale > 1.0 ? "input_upscaled" : "input_downscaled";
            prepared_frames[frame_index] = upscale_bilinear(*working, scale);
            frame_prepared[frame_index] = true;
            any_prepared = true;
        }
        scale_events.push_back(std::move(event));
    }
    // 有任一帧被预处理才切换到副本；未被处理的帧按原图补齐（保持输入顺序/页数）。
    if (any_prepared) {
        for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
            if (!frame_prepared[frame_index]) {
                prepared_frames[frame_index] = frames[frame_index];
            }
        }
    }
    const std::span<const common::Image> effective_frames =
        any_prepared ? std::span<const common::Image>(prepared_frames) : frames;
    Result<PurifiedSet> result = [&]() -> Result<PurifiedSet> {
        switch (to_purify_class(profile.cls)) {
            case PurifyClass::kP:
                // P 的尺度由页面内实测 staff 线距决定；recognition 的 min_tab_band_px
                // 只作 profile 证据，不再参与 P 页缩放。
                return detail::purify_pages(effective_frames, options);
            case PurifyClass::kV:
                return detail::purify_video(effective_frames, profile, options);
            case PurifyClass::kS:
                return detail::purify_scroll(effective_frames, options);
        }
        return detail::purify_pages(effective_frames, options);
    }();
    if (result && !scale_events.empty()) {
        result.value().report.input_scale_events = scale_events;
    }
    if (result) {
        // 系统行识别/重排放在各流程产出页之后统一做：V/S 要先拼页才有稳定的行几何，
        // 行结构来自 profile.rows（声明），不从 options 传。
        if (auto applied =
                detail::apply_system_layout(result.value(), profile.rows, options);
            !applied) {
            return applied.error();
        }
        const auto finished = std::chrono::steady_clock::now();
        const double duration_ms =
            std::chrono::duration<double, std::milli>(finished - started).count();
        result.value().report.duration_ms = duration_ms;
        result.value().report.output_pages = static_cast<int>(result.value().pages.size());
    }
    return result;
}

Result<void> purify_append(PurifiedSet& sink, const common::Image& frame,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options) {
    if (frame.empty()) {
        return common::make_error(common::ErrorCode::kImageInvalid, "no input frames");
    }
    // 流式入口只支持 P（见下方错误分支）；V/S 的 deg 归一化只在批量入口做。
    if (to_purify_class(profile.cls) != PurifyClass::kP) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "purify_append: streaming is only implemented for class P; use purify(span) for V/S");
    }
    common::Image effective_frame = frame;
    const int stream_input_side = effective_input_max_side(options);
    if (stream_input_side > 0) {
        const int longest = std::max(frame.width, frame.height);
        if (longest > stream_input_side) {
            effective_frame = upscale_bilinear(
                frame, static_cast<double>(stream_input_side) / longest);
        }
    }
    const auto started = std::chrono::steady_clock::now();
    // P 的尺度归一化（实测 staff 线距 → 20deg）在 append_clean_page/p_flow 内完成。
    auto appended = detail::append_clean_page(sink, effective_frame, options);
    if (!appended) {
        return appended;
    }
    if (!sink.pages.empty()) {
        int first_index = 1;
        for (std::size_t index = 0; index + 1 < sink.pages.size(); ++index) {
            first_index += static_cast<int>(sink.pages[index].systems.size());
        }
        if (auto applied = detail::apply_system_layout_to_page(
                sink.pages.back(), profile.rows, options, first_index, sink.report.warnings);
            !applied) {
            return applied;
        }
    }
    const auto finished = std::chrono::steady_clock::now();
    sink.report.duration_ms +=
        std::chrono::duration<double, std::milli>(finished - started).count();
    sink.report.output_pages = static_cast<int>(sink.pages.size());
    return {};
}

common::Result<void> dump(const PurifiedSet& set, const common::DumpOptions& options) {
    return detail::dump_set(set, options);
}

namespace detail {

double estimate_staff_spacing_px(const common::Image& image) {
    // task-82（Lead 指定 v3）：灰度阈值≈max(150,min(215,otsu+70))；
    // 每行最长横向暗 run >0.20×页宽 → 行峰，聚类线中心；
    // gaps 8–60px 直方图取**最高频 gap**（并列取最小，避免 34/53 双倍）；
    // 样本≥3、deg∈[8,30] 才有效，否则返回 0（estimated=0，不缩放）。
    if (image.empty() || image.width < 64 || image.height < 64) {
        return 0.0;
    }
    const int channels = image.channels;
    // Otsu（仅用灰度直方图，不依赖 OpenCV）
    std::vector<long long> histogram(256, 0);
    long long total = 0;
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * channels;
            const int luminance = channels >= 3
                                      ? (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000
                                      : pixel[0];
            ++histogram[static_cast<std::size_t>(luminance)];
            ++total;
        }
    }
    double sum = 0.0;
    for (int value = 0; value < 256; ++value) {
        sum += static_cast<double>(value) * histogram[static_cast<std::size_t>(value)];
    }
    double sum_background = 0.0;
    long long weight_background = 0;
    double best_variance = -1.0;
    int otsu = 128;
    for (int value = 0; value < 256; ++value) {
        weight_background += histogram[static_cast<std::size_t>(value)];
        if (weight_background == 0) {
            continue;
        }
        const long long weight_foreground = total - weight_background;
        if (weight_foreground == 0) {
            break;
        }
        sum_background += static_cast<double>(value) * histogram[static_cast<std::size_t>(value)];
        const double mean_background = sum_background / weight_background;
        const double mean_foreground = (sum - sum_background) / weight_foreground;
        const double variance = static_cast<double>(weight_background) *
                                static_cast<double>(weight_foreground) *
                                (mean_background - mean_foreground) *
                                (mean_background - mean_foreground);
        if (variance > best_variance) {
            best_variance = variance;
            otsu = value;
        }
    }
    const int threshold = std::clamp(otsu + 70, 150, 215);
    const int min_run = std::max(8, image.width / 5);   // 0.20×页宽
    std::vector<int> line_centers;
    int y = 0;
    while (y < image.height) {
        const auto row_is_line = [&](int row_index) {
            const uint8_t* data = image.row(row_index);
            int run = 0;
            int longest = 0;
            for (int x = 0; x < image.width; ++x) {
                const uint8_t* pixel = data + static_cast<std::size_t>(x) * channels;
                const int luminance = channels >= 3
                                          ? (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000
                                          : pixel[0];
                if (luminance < threshold) {
                    ++run;
                    longest = std::max(longest, run);
                } else {
                    run = 0;
                }
            }
            return longest >= min_run;
        };
        if (!row_is_line(y)) {
            ++y;
            continue;
        }
        int end_row = y;
        long long weight = 0;
        long long weighted_sum = 0;
        while (end_row < image.height && row_is_line(end_row)) {
            const uint8_t* data = image.row(end_row);
            int dark = 0;
            for (int x = 0; x < image.width; ++x) {
                const uint8_t* pixel = data + static_cast<std::size_t>(x) * channels;
                const int luminance = channels >= 3
                                          ? (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000
                                          : pixel[0];
                dark += luminance < threshold ? 1 : 0;
            }
            weight += dark;
            weighted_sum += static_cast<long long>(dark) * end_row;
            ++end_row;
        }
        line_centers.push_back(
            static_cast<int>(weighted_sum / std::max<long long>(1, weight)));
        y = end_row;
    }
    if (line_centers.size() < 3) {
        return 0.0;
    }
    std::vector<int> histogram_gaps(61, 0);
    int samples = 0;
    for (std::size_t index = 1; index < line_centers.size(); ++index) {
        const int gap = line_centers[index] - line_centers[index - 1];
        if (gap >= 8 && gap <= 60) {
            ++histogram_gaps[static_cast<std::size_t>(gap)];
            ++samples;
        }
    }
    if (samples < 3) {
        return 0.0;
    }
    int best_gap = 0;
    int best_count = 0;
    for (int gap = 8; gap <= 60; ++gap) {
        const int count = histogram_gaps[static_cast<std::size_t>(gap)];
        if (count > best_count) {
            best_count = count;
            best_gap = gap;
        }
    }
    if (best_gap < 8 || best_gap > 30 || best_count < 2) {
        return 0.0;
    }
    return static_cast<double>(best_gap);
}

}  // namespace detail

}  // namespace aiaomr::purify
