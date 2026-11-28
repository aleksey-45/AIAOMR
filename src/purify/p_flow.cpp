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
#include "mask/overlay.hpp"
#include "normalize/color.hpp"
#include "normalize/denoise.hpp"
#include "normalize/orientation.hpp"
#include "page_finalize.hpp"
#include "warnings.hpp"

namespace aiaomr::purify::detail {
namespace {

Result<PurifiedPage> process_clean_page(const common::Image& frame,
                                        const PurifyOptions& options, int tab_band_px,
                                        std::vector<PurifyWarning>& warnings) {
    auto normalized = detail::orient(frame);
    if (!normalized) {
        return normalized.error();
    }
    // 缩放上限：max_side_px 是硬上限；给定 TAB 弦组块下限时再收紧，
    // 保证缩完最小的一组 TAB 仍有 target_tab_band_px 高。只缩不放。
    int side = options.max_side_px;
    if (options.target_tab_band_px > 0 && tab_band_px > 0) {
        const double allowed = static_cast<double>(options.target_tab_band_px) /
                               static_cast<double>(tab_band_px);
        if (allowed < 1.0) {
            const int longest =
                std::max(normalized.value().width, normalized.value().height);
            side = std::min(
                side, std::max(1, static_cast<int>(std::lround(longest * allowed))));
        }
    }
    common::Image working = detail::downscale_rgb(normalized.value(), side);
    if (options.enable_denoise) {
        detail::median_denoise(working);
    }
    Mask page_mask = detail::make_mask(working.width, working.height);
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
        const double min_deg = std::fabs(options.min_deskew_deg);
        const double max_deg = std::fabs(options.max_deskew_deg);
        if (std::fabs(angle) > max_deg) {
            add_warning(warnings, "deskew_skipped",
                        "skew " + std::to_string(angle) + " deg exceeds max " +
                            std::to_string(max_deg) + "; page kept unrotated",
                        box);
        } else if (std::fabs(angle) > min_deg) {
            auto rotated = detail::rotate_to_level(working, angle);
            if (!rotated) {
                return rotated.error();
            }
            working = rotated.take();
            if (auto rotated_mask = detail::rotate_mask_nearest(page_mask, angle); rotated_mask) {
                page_mask = rotated_mask.take();
            }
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
    // 旋转白底扩边会让画布重新超过 max_side_px；这里统一再收敛一次（不二次旋转）。
    // content/mask 与 image 同步缩放，保证三者在同一页面坐标下。
    const int max_side = detail::effective_max_side(options.max_side_px);
    const int longest = std::max(working.width, working.height);
    if (longest > max_side) {
        const double scale = static_cast<double>(max_side) / static_cast<double>(longest);
        const int width = std::max(1, static_cast<int>(std::lround(working.width * scale)));
        const int height = std::max(1, static_cast<int>(std::lround(working.height * scale)));
        box = detail::scale_rect(
            box, static_cast<double>(width) / static_cast<double>(working.width),
            static_cast<double>(height) / static_cast<double>(working.height), width, height);
        working = detail::resize_rgb(working, width, height);
        page_mask = detail::resize_mask(page_mask, width, height);
        if (page_mask.empty()) {
            page_mask = detail::make_mask(width, height);
        }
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
    page.mask = std::move(page_mask);
    page.source_id = frame_source_id(0);
    return page;
}

}  // namespace

Result<void> append_clean_page(PurifiedSet& sink, const common::Image& frame,
                               const PurifyOptions& options, int tab_band_px) {
    const std::size_t index = static_cast<std::size_t>(sink.report.input_frames);
    auto page = process_clean_page(frame, options, tab_band_px, sink.report.warnings);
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
                                 const PurifyOptions& options, int tab_band_px) {
    PurifiedSet set;
    set.report.cls = PurifyClass::kP;
    for (std::size_t index = 0; index < frames.size(); ++index) {
        auto appended = append_clean_page(set, frames[index], options, tab_band_px);
        if (!appended) {
            return appended.error();
        }
    }
    set.report.input_frames = static_cast<int>(frames.size());
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

}  // namespace aiaomr::purify::detail
