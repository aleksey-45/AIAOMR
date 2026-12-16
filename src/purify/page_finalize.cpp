#include "page_finalize.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "crop/content_box.hpp"
#include "internal/image_ops.hpp"
#include "internal/page_ops.hpp"
#include "mask/overlay.hpp"
#include "page_finalize_internal.hpp"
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

} // namespace

std::string frame_source_id(int index) {
    return "frame_" + pad_id(index);
}

void translate_system(ScoreSystem& system, int dx, int dy) {
    system.band.x += dx;
    system.band.y += dy;
    system.core.x += dx;
    system.core.y += dy;
    for (RowLine& row : system.rows) {
        for (float& line : row.lines) {
            line += static_cast<float>(dy);
        }
    }
}

void crop_page_to_content(PurifiedPage& page, double content_margin,
                          std::vector<PurifyWarning>& warnings) {
    if (page.image.empty()) {
        return;
    }
    const common::Rect page_rect{0, 0, page.image.width, page.image.height};
    common::Rect box;
    if (const auto found = detail::find_content_box(page.image, content_margin); found) {
        box = common::intersect(found.value(), page_rect);
    } else {
        add_warning(warnings, "content_not_found",
                    "content box not found; whole page kept for review", std::nullopt);
        return;
    }
    if (box.empty() || (box.width >= page_rect.width && box.height >= page_rect.height)) {
        return;
    }
    page.image = detail::crop_image(page.image, box);
    if (!page.mask.empty()) {
        page.mask = detail::crop_mask(page.mask, box);
    }
    std::vector<int> seams;
    seams.reserve(page.seams.size());
    for (const int seam : page.seams) {
        const int y = seam - box.y;
        if (y >= 0 && y < page.image.height) {
            seams.push_back(y);
        }
    }
    page.seams = std::move(seams);
    for (SystemOrigin& origin : page.system_origins) {
        origin.band.x -= box.x;
        origin.band.y -= box.y;
    }
    for (ScoreSystem& system : page.systems) {
        translate_system(system, -box.x, -box.y);
    }
}

PurifiedPage finalize_page(common::Image image, Mask mask, std::vector<int> seams,
                           std::vector<SystemOrigin> origins, std::string source_id,
                           const PurifyOptions& options, std::vector<PurifyWarning>& warnings) {
    PurifiedPage page;
    if (image.empty()) {
        return page;
    }
    if (!options.keep_page_mask) {
        // 页面级 mask 只服务 dump/review 证据，下游层不读；不要求时直接弃掉，
        // 既不为"全 0 的一张 W*H"再分配，也不把调用方的副本一路带下去。
        mask = Mask{};
    }
    const int max_side = effective_page_max_side(options);
    const int longest = std::max(image.width, image.height);
    if (longest > max_side) {
        const int old_width = image.width;
        const int old_height = image.height;
        const LineMetrics metrics_before = estimate_line_metrics(image);
        const double scale = static_cast<double>(max_side) / static_cast<double>(longest);
        const int width = std::max(1, static_cast<int>(std::lround(image.width * scale)));
        const int height = std::max(1, static_cast<int>(std::lround(image.height * scale)));
        add_page_scale_warnings(warnings, old_width, old_height, width, height, scale,
                                metrics_before);
        image = detail::resize_rgb(image, width, height);
        if (!mask.empty()) {
            mask = detail::resize_mask(mask, width, height);
        }
        seams = scale_seams_for_page(seams, scale, height);
        // 合并证据的 band 也要跟着缩放，否则 apply 按页坐标匹配会错位。
        for (SystemOrigin& origin : origins) {
            origin.band = detail::scale_rect(origin.band, scale, scale, width, height);
        }
    }
    if (!mask.empty() && (mask.width != image.width || mask.height != image.height)) {
        mask = detail::resize_mask(mask, image.width, image.height);
    }
    page.image = std::move(image);
    page.mask = std::move(mask);
    page.seams = std::move(seams);
    page.source_id = std::move(source_id);
    page.system_origins = std::move(origins);
    crop_page_to_content(page, options.content_margin, warnings);
    return page;
}

// 页 source_id：优先用 CLI 填的输入文件名（PurifyOptions.source_ids），
// 单帧=文件名；同帧切页=文件名-partN；多帧连续=first..last；不连续=a+b+c。
// 无 source_ids 时回退 frame_XXX（测试/内部调用）。
std::string source_names_for_page(const std::vector<int>& indices, const PurifyOptions& options,
                                  const std::string& prefix) {
    if (options.source_ids.empty()) {
        return join_source_ids(indices, prefix);
    }
    const auto name_of = [&](int index) {
        if (index >= 0 && static_cast<std::size_t>(index) < options.source_ids.size()) {
            return options.source_ids[static_cast<std::size_t>(index)];
        }
        return prefix + pad_id(std::max(0, index));
    };
    if (indices.empty()) {
        return prefix + "000";
    }
    if (indices.size() == 1) {
        return name_of(indices.front());
    }
    bool consecutive = true;
    for (std::size_t position = 1; position < indices.size(); ++position) {
        if (indices[position] != indices[position - 1] + 1) {
            consecutive = false;
            break;
        }
    }
    if (consecutive) {
        return name_of(indices.front()) + ".." + name_of(indices.back());
    }
    std::string joined = name_of(indices.front());
    for (std::size_t position = 1; position < indices.size(); ++position) {
        joined += "+" + name_of(indices[position]);
    }
    return joined;
}

void append_stitched_pages(const StitchOutput& stitched, std::span<const int> source_map,
                           const std::string& prefix, const PurifyOptions& options,
                           PurifiedSet& set) {
    const int max_pages = detail::effective_max_pages(options.max_pages);
    const int max_side = effective_page_max_side(options);
    bool truncated = false;
    for (const StitchedPage& stitched_page : stitched.pages) {
        if (truncated) {
            break;
        }
        // P0-3：超 max_side 先按 stitch 页来源（seams）切页；切不动才在 finalize_page 里缩放。
        const std::vector<SplitPart> parts = split_by_seams(stitched_page, max_side);
        if (parts.size() > 1) {
            add_warning(set.report.warnings, "page_split",
                        "stitched page split by seams into " + std::to_string(parts.size()) +
                            " pages (height=" + std::to_string(stitched_page.image.height) +
                            " > max_side=" + std::to_string(max_side) + ")",
                        common::Rect{0, 0, stitched_page.image.width, stitched_page.image.height});
        }
        const std::vector<int> original_indices =
            collect_unique_source_indices(stitched_page, source_map);
        const std::string base_source_id = source_names_for_page(original_indices, options, prefix);
        if (append_split_parts(parts, base_source_id, original_indices, options, max_pages, set)) {
            truncated = true;
        }
    }
    mark_degraded_report(options, set);
}

} // namespace aiaomr::purify::detail
