#include "page_finalize.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "crop/content_box.hpp"
#include "internal/image_ops.hpp"
#include "internal/page_ops.hpp"
#include "mask/overlay.hpp"
#include "normalize/color.hpp"
#include "warnings.hpp"

namespace aiaomr::purify::detail {
namespace {

std::string pad_id(int value) {
    std::string text = std::to_string(std::max(0, value));
    while (text.size() < 3) {
        text.insert(text.begin(), '0');
    }
    return text;
}

std::string join_source_ids(const std::vector<int>& indices, const std::string& prefix) {
    if (indices.empty()) {
        return prefix + "000";
    }
    if (indices.size() == 1) {
        return prefix + pad_id(indices.front());
    }
    bool consecutive = true;
    for (std::size_t position = 1; position < indices.size(); ++position) {
        if (indices[position] != indices[position - 1] + 1) {
            consecutive = false;
            break;
        }
    }
    if (consecutive) {
        return prefix + pad_id(indices.front()) + ".." + prefix + pad_id(indices.back());
    }
    std::string joined = prefix + pad_id(indices.front());
    for (std::size_t position = 1; position < indices.size(); ++position) {
        joined += "+" + prefix + pad_id(indices[position]);
    }
    return joined;
}

}  // namespace

std::string frame_source_id(int index) { return "frame_" + pad_id(index); }

PurifiedPage finalize_page(common::Image image, Mask mask, std::vector<int> seams,
                           std::vector<SystemOrigin> origins, std::string source_id,
                           const PurifyOptions& options, std::vector<PurifyWarning>& warnings) {
    PurifiedPage page;
    if (image.empty()) {
        return page;
    }
    const int max_side = detail::effective_max_side(options.max_side_px);
    const int longest = std::max(image.width, image.height);
    if (longest > max_side) {
        const double scale = static_cast<double>(max_side) / static_cast<double>(longest);
        const int width = std::max(1, static_cast<int>(std::lround(image.width * scale)));
        const int height = std::max(1, static_cast<int>(std::lround(image.height * scale)));
        image = detail::resize_rgb(image, width, height);
        if (!mask.empty()) {
            mask = detail::resize_mask(mask, width, height);
        }
        std::vector<int> scaled_seams;
        scaled_seams.reserve(seams.size());
        for (const int seam : seams) {
            const int value = std::clamp(static_cast<int>(std::lround(seam * scale)), 0,
                                         std::max(0, height - 1));
            if (scaled_seams.empty() || scaled_seams.back() != value) {
                scaled_seams.push_back(value);
            }
        }
        if (!std::is_sorted(scaled_seams.begin(), scaled_seams.end())) {
            std::sort(scaled_seams.begin(), scaled_seams.end());
            scaled_seams.erase(std::unique(scaled_seams.begin(), scaled_seams.end()),
                               scaled_seams.end());
        }
        seams = std::move(scaled_seams);
        // 合并证据的 band 也要跟着缩放，否则 apply 按页坐标匹配会错位。
        for (SystemOrigin& origin : origins) {
            origin.band =
                detail::scale_rect(origin.band, scale, scale, width, height);
        }
    }
    if (mask.empty() || mask.width != image.width || mask.height != image.height) {
        mask = detail::resize_mask(mask, image.width, image.height);
        if (mask.empty()) {
            mask = detail::make_mask(image.width, image.height);
        }
    }
    common::Rect content;
    if (const auto found = detail::find_content_box(image, options.content_margin); found) {
        content = found.value();
    } else {
        add_warning(warnings, "content_not_found",
                    "content box not found; whole page kept for review", std::nullopt);
        content = common::Rect{0, 0, image.width, image.height};
    }
    page.image = std::move(image);
    page.content = content;
    page.mask = std::move(mask);
    page.seams = std::move(seams);
    page.source_id = std::move(source_id);
    page.system_origins = std::move(origins);
    return page;
}

void append_stitched_pages(const StitchOutput& stitched, std::span<const int> source_map,
                           const std::string& prefix, const PurifyOptions& options,
                           PurifiedSet& set) {
    const int max_pages = detail::effective_max_pages(options.max_pages);
    for (const StitchedPage& stitched_page : stitched.pages) {
        if (static_cast<int>(set.pages.size()) >= max_pages) {
            add_warning(set.report.warnings, "max_pages_exceeded",
                        "output pages truncated at max_pages=" + std::to_string(max_pages),
                        std::nullopt);
            break;
        }
        std::vector<int> original_indices;
        original_indices.reserve(stitched_page.sources.size());
        for (const int position : stitched_page.sources) {
            if (position >= 0 && static_cast<std::size_t>(position) < source_map.size()) {
                original_indices.push_back(source_map[static_cast<std::size_t>(position)]);
            }
        }
        const std::string source_id = join_source_ids(original_indices, prefix);
        PurifiedPage page = finalize_page(stitched_page.image, stitched_page.mask,
                                          stitched_page.seams, stitched_page.system_origins,
                                          source_id, options, set.report.warnings);
        if (page.image.empty()) {
            continue;
        }
        page.index = static_cast<int>(set.pages.size());
        set.pages.push_back(std::move(page));
    }
}

}  // namespace aiaomr::purify::detail
