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
#include "internal/image_ops.hpp"
#include "internal/input_scale.hpp"
#include "scroll_flow.hpp"
#include "system/apply.hpp"
#include "system/strip.hpp"
#include "video_flow.hpp"

namespace aiaomr::purify {
namespace {

// 输入类别 → purify 流程类别。Unknown 按 P 兜底是刻意的公共 API 行为：CLI 侧由 --class /
// recognition 守卫（未知类别不会走到这里），直接调用 purify 的调用方需自行保证已分类。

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

// 有效 RowPlan：优先 profile.row_plan（CLI 覆盖 AI 观察后的计划）；为空时退回旧 flat
// profile.rows 的单个未绑定 pattern（旧 API/旧 profile 兼容）。
common::RowPlan effective_row_plan(const recognition::ImageProfile& profile) {
    if (!profile.row_plan.patterns.empty()) {
        return profile.row_plan;
    }
    return common::row_plan_from_kinds(profile.rows);
}

// 批量入口共用收尾：回填输入尺度事件 → 系统行识别/重排 → 计时与页数。结果本身失败时
// 不动它（调用方原样返回失败结果）；仅收尾步骤自身失败时返回错误。
void snapshot_page_size(PurifiedPage& page) {
    if (!page.image.empty()) {
        page.image_width = page.image.width;
        page.image_height = page.image.height;
    }
}

common::Result<void> finalize_batch(Result<PurifiedSet>& result,
                                    const recognition::ImageProfile& profile,
                                    const PurifyOptions& options,
                                    std::vector<PurifyScaleEvent> scale_events,
                                    std::chrono::steady_clock::time_point started) {
    if (!result) {
        return {};
    }
    if (!scale_events.empty()) {
        result.value().report.input_scale_events = std::move(scale_events);
    }
    // 系统行识别/重排放在各流程产出页之后统一做：V/S 要先拼页才有稳定的行几何，
    // 行结构来自有效 RowPlan（profile.row_plan，退回 flat profile.rows），不从 options 传。
    if (auto applied =
            detail::apply_system_layout(result.value(), effective_row_plan(profile), options);
        !applied) {
        return applied.error();
    }
    detail::rebuild_system_records(result.value());
    const auto finished = std::chrono::steady_clock::now();
    result.value().report.duration_ms =
        std::chrono::duration<double, std::milli>(finished - started).count();
    result.value().report.output_pages = static_cast<int>(result.value().pages.size());
    for (PurifiedPage& page : result.value().pages) {
        snapshot_page_size(page);
    }
    return {};
}

} // namespace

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
                           const recognition::ImageProfile& profile, const PurifyOptions& options) {
    if (frames.empty()) {
        return common::make_error(common::ErrorCode::kImageInvalid, "no input frames");
    }
    const auto started = std::chrono::steady_clock::now();
    const PurifyClass cls = to_purify_class(profile.cls);
    // 顺序：先按 input_max_side 预降采样，再做尺度归一化；避免放大后又被 input_max_side
    // 二次压回。预处理结果只在确有帧被改尺寸时才接管（否则继续用原图，避免整页拷贝）。
    std::vector<common::Image> prepared_frames(frames.size());
    std::vector<uint8_t> frame_prepared(frames.size(), false);
    bool any_prepared = false;
    std::vector<PurifyScaleEvent> scale_events;
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        detail::InputScaleChange change = detail::scale_input_frame(
            frames[frame_index], static_cast<int>(frame_index), cls, options);
        if (change.image.has_value()) {
            prepared_frames[frame_index] = std::move(*change.image);
            frame_prepared[frame_index] = true;
            any_prepared = true;
        }
        if (change.event.has_value()) {
            scale_events.push_back(std::move(*change.event));
        }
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
        switch (cls) {
        case PurifyClass::kP:
            // P 的尺度由页面内实测 staff 线距决定；recognition 不再提供页级尺度估计。
            return detail::purify_pages(effective_frames, options);
        case PurifyClass::kV:
            return detail::purify_video(effective_frames, profile, options);
        case PurifyClass::kS:
            return detail::purify_scroll(effective_frames, options);
        }
        return detail::purify_pages(effective_frames, options);
    }();
    if (auto finalized = finalize_batch(result, profile, options, std::move(scale_events), started);
        !finalized) {
        return finalized.error();
    }
    return result;
}

Result<PurifiedSet> purify_owned(std::vector<common::Image> frames,
                                 std::span<const std::filesystem::path> raw_paths,
                                 const recognition::ImageProfile& profile,
                                 const PurifyOptions& options) {
    if (frames.empty()) {
        return common::make_error(common::ErrorCode::kImageInvalid, "no input frames");
    }
    const auto started = std::chrono::steady_clock::now();
    const PurifyClass cls = to_purify_class(profile.cls);
    // 原地输入尺度预处理：只对真的改尺寸的帧重采样，不再给全部帧复制一份 prepared；
    // V 的 raw-deskew-before-clean 回退需要原图时按 raw_paths 惰性重解码。
    std::vector<PurifyScaleEvent> scale_events;
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        detail::InputScaleChange change = detail::scale_input_frame(
            frames[frame_index], static_cast<int>(frame_index), cls, options);
        if (change.image.has_value()) {
            frames[frame_index] = std::move(*change.image);
        }
        if (change.event.has_value()) {
            scale_events.push_back(std::move(*change.event));
        }
    }
    Result<PurifiedSet> result = [&]() -> Result<PurifiedSet> {
        switch (cls) {
        case PurifyClass::kV:
            // V 接管所有权：预处理/清洗原地移走帧；raw_paths 只服务惰性 raw 回退。
            return detail::purify_video_owned(std::move(frames), raw_paths, profile, options);
        case PurifyClass::kP:
            return detail::purify_pages(std::span<const common::Image>(frames), options);
        case PurifyClass::kS:
            return detail::purify_scroll(std::span<const common::Image>(frames), options);
        }
        return detail::purify_pages(std::span<const common::Image>(frames), options);
    }();
    // 输入帧在流程返回后即无用：V 已 move 接管；P/S 仍持有解码输入，在 finalize（系统识别/
    // restack 可能再分配重排页）前释放，压低批处理峰值；结果已产出，不影响输出字节。
    frames.clear();
    frames.shrink_to_fit();
    if (auto finalized = finalize_batch(result, profile, options, std::move(scale_events), started);
        !finalized) {
        return finalized.error();
    }
    return result;
}

Result<void> purify_append(PurifiedSet& sink, common::Image frame,
                           const recognition::ImageProfile& profile, const PurifyOptions& options) {
    if (frame.empty()) {
        return common::make_error(common::ErrorCode::kImageInvalid, "no input frames");
    }
    // 流式入口只支持 P（见下方错误分支）；V/S 的 deg 归一化只在批量入口做。
    if (to_purify_class(profile.cls) != PurifyClass::kP) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "purify_append: streaming is only implemented for class P; use purify(span) for V/S");
    }
    const int stream_input_side = effective_input_max_side(options);
    if (stream_input_side > 0) {
        const int longest = std::max(frame.width, frame.height);
        if (longest > stream_input_side) {
            const double scale =
                static_cast<double>(stream_input_side) / static_cast<double>(longest);
            const int width = std::max(1, static_cast<int>(std::lround(frame.width * scale)));
            const int height = std::max(1, static_cast<int>(std::lround(frame.height * scale)));
            frame = detail::resize_rgb(frame, width, height);
        }
    }
    const auto started = std::chrono::steady_clock::now();
    // P 的尺度归一化（实测 staff 线距 → 20–30deg）在 append_clean_page/p_flow 内完成。
    auto appended = detail::append_clean_page(sink, std::move(frame), options);
    if (!appended) {
        return appended;
    }
    // P restack 要等全曲页边界确定后才能重排：append 期只净化/追加，布局交给 purify_finish。
    if (!options.restack && !sink.pages.empty()) {
        int first_index = 1;
        for (std::size_t index = 0; index + 1 < sink.pages.size(); ++index) {
            first_index += static_cast<int>(sink.pages[index].systems.size());
        }
        if (auto applied =
                detail::apply_system_layout_to_page(sink.pages.back(), effective_row_plan(profile),
                                                    options, first_index, sink.report.warnings);
            !applied) {
            return applied;
        }
        detail::append_system_records(sink, sink.pages.back());
        snapshot_page_size(sink.pages.back());
    }
    const auto finished = std::chrono::steady_clock::now();
    sink.report.duration_ms +=
        std::chrono::duration<double, std::milli>(finished - started).count();
    sink.report.output_pages = static_cast<int>(sink.pages.size());
    return {};
}

Result<void> purify_finish(PurifiedSet& sink, const recognition::ImageProfile& profile,
                           const PurifyOptions& options) {
    // 只服务 P restack 流式：append 期把布局推迟到全曲页边界可知后一次性做（与批量
    // finalize_batch 的 apply_system_layout 同一入口）。非 restack 流式逐页已布局，不调用。
    if (to_purify_class(profile.cls) != PurifyClass::kP || !options.restack) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "purify_finish: only valid for P restack streaming; non-restack streaming lays out "
            "each page in purify_append");
    }
    const auto started = std::chrono::steady_clock::now();
    if (auto applied = detail::apply_system_layout(sink, effective_row_plan(profile), options);
        !applied) {
        return applied.error();
    }
    detail::rebuild_system_records(sink);
    const auto finished = std::chrono::steady_clock::now();
    sink.report.duration_ms +=
        std::chrono::duration<double, std::milli>(finished - started).count();
    sink.report.output_pages = static_cast<int>(sink.pages.size());
    for (PurifiedPage& page : sink.pages) {
        snapshot_page_size(page);
    }
    return {};
}

common::Result<void> dump(const PurifiedSet& set, const common::DumpOptions& options) {
    return detail::dump_set(set, options);
}

common::Result<void> dump_window(std::span<const PurifiedPage> pages, const PurifyReport& report,
                                 const common::DumpOptions& options, bool append_annotations) {
    return detail::dump_window(pages, report, options, append_annotations);
}

namespace detail {

InputScaleChange scale_input_frame(const common::Image& frame, int frame_index, PurifyClass cls,
                                   const PurifyOptions& options) {
    InputScaleChange change;
    const int input_side = effective_input_max_side(options);
    const int longest = std::max(frame.width, frame.height);
    const bool needs_downscale = input_side > 0 && longest > input_side;
    common::Image base;
    const common::Image* working = &frame;
    if (needs_downscale) {
        const double scale = static_cast<double>(input_side) / static_cast<double>(longest);
        const int width = std::max(1, static_cast<int>(std::lround(frame.width * scale)));
        const int height = std::max(1, static_cast<int>(std::lround(frame.height * scale)));
        base = resize_rgb(frame, width, height);
        working = &base;
    }
    if (cls == PurifyClass::kP) {
        // P 的尺度归一化在 p_flow 页内完成（实测 staff 线距 → 20–30deg）；这里只保留
        // input_max_side 预降采样，不按 V/S 的 [min,max] 上下界重采样。
        if (needs_downscale) {
            change.image = std::move(base);
        }
        return change;
    }
    const double estimated = estimate_staff_spacing_px(*working);
    PurifyScaleEvent event;
    event.frame = frame_index;
    event.estimated_deg = static_cast<int>(std::lround(estimated));
    event.target_deg = event.estimated_deg;
    event.scale = 1.0;
    if (estimated <= 0.0) {
        event.code = "input_scale_unknown";
        change.event = std::move(event);
        if (needs_downscale) {
            change.image = std::move(base);
        }
        return change;
    }
    double target = estimated;
    if (options.min_staff_spacing_px > 0.0 && estimated < options.min_staff_spacing_px * 0.8) {
        target = options.min_staff_spacing_px;
    } else if (options.max_staff_spacing_px > 0.0 &&
               estimated > options.max_staff_spacing_px * 1.2) {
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
            change.image = std::move(base);
        }
    } else {
        event.code = scale > 1.0 ? "input_upscaled" : "input_downscaled";
        const int width = std::max(1, static_cast<int>(std::lround(working->width * scale)));
        const int height = std::max(1, static_cast<int>(std::lround(working->height * scale)));
        change.image = resize_rgb(*working, width, height);
    }
    change.event = std::move(event);
    return change;
}

void scale_input_frames_in_place(std::vector<common::Image>& frames, PurifyClass cls,
                                 const PurifyOptions& options) {
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        InputScaleChange change =
            scale_input_frame(frames[frame_index], static_cast<int>(frame_index), cls, options);
        if (change.image.has_value()) {
            frames[frame_index] = std::move(*change.image);
        }
    }
}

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
            const int luminance = common::luma_rgb(pixel, channels);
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
        const double variance =
            static_cast<double>(weight_background) * static_cast<double>(weight_foreground) *
            (mean_background - mean_foreground) * (mean_background - mean_foreground);
        if (variance > best_variance) {
            best_variance = variance;
            otsu = value;
        }
    }
    const int threshold = std::clamp(otsu + 70, 150, 215);
    const int min_run = std::max(8, image.width / 5); // 0.20×页宽
    std::vector<int> line_centers;
    int y = 0;
    while (y < image.height) {
        const auto row_is_line = [&](int row_index) {
            const uint8_t* data = image.row(row_index);
            int run = 0;
            int longest = 0;
            for (int x = 0; x < image.width; ++x) {
                const uint8_t* pixel = data + static_cast<std::size_t>(x) * channels;
                const int luminance = common::luma_rgb(pixel, channels);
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
                const int luminance = common::luma_rgb(pixel, channels);
                dark += luminance < threshold ? 1 : 0;
            }
            weight += dark;
            weighted_sum += static_cast<long long>(dark) * end_row;
            ++end_row;
        }
        line_centers.push_back(static_cast<int>(weighted_sum / std::max<long long>(1, weight)));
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

} // namespace detail

} // namespace aiaomr::purify
