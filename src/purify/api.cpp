#include "aiaomr/purify/api.hpp"

#include <chrono>
#include <string_view>
#include <utility>

#include "evidence/dump.hpp"
#include "p_flow.hpp"
#include "scroll_flow.hpp"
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
                return detail::purify_pages(frames, options);
            case PurifyClass::kV:
                return detail::purify_video(frames, options);
            case PurifyClass::kS:
                return detail::purify_scroll(frames, options);
        }
        return detail::purify_pages(frames, options);
    }();
    if (result) {
        const auto finished = std::chrono::steady_clock::now();
        const double duration_ms =
            std::chrono::duration<double, std::milli>(finished - started).count();
        result.value().report.duration_ms = duration_ms;
        result.value().report.output_pages = static_cast<int>(result.value().pages.size());
    }
    return result;
}

void dump(const PurifiedSet& set, const common::DumpOptions& options) {
    detail::dump_set(set, options);
}

}  // namespace aiaomr::purify
