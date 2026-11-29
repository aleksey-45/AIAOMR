#include "aiaomr/purify/api.hpp"

#include <chrono>
#include <cstddef>
#include <string_view>
#include <utility>

#include "evidence/dump.hpp"
#include "p_flow.hpp"
#include "scroll_flow.hpp"
#include "system/apply.hpp"
#include "video_flow.hpp"

namespace aiaomr::purify {
namespace {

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
    Result<PurifiedSet> result = [&]() -> Result<PurifiedSet> {
        switch (to_purify_class(profile.cls)) {
            case PurifyClass::kP:
                return detail::purify_pages(frames, options, profile.min_tab_band_px);
            case PurifyClass::kV:
                return detail::purify_video(frames, profile, options);
            case PurifyClass::kS:
                return detail::purify_scroll(frames, options);
        }
        return detail::purify_pages(frames, options, profile.min_tab_band_px);
    }();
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
    if (to_purify_class(profile.cls) != PurifyClass::kP) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "purify_append: streaming is only implemented for class P; use purify(span) for V/S");
    }
    const auto started = std::chrono::steady_clock::now();
    auto appended = detail::append_clean_page(sink, frame, options, profile.min_tab_band_px);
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

void dump(const PurifiedSet& set, const common::DumpOptions& options) {
    detail::dump_set(set, options);
}

}  // namespace aiaomr::purify
