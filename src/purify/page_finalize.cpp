#include "page_finalize.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "crop/content_box.hpp"
#include "internal/image_ops.hpp"
#include "internal/page_ops.hpp"
#include "mask/overlay.hpp"
#include "stitch/overlap.hpp"
#include "system/apply.hpp"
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

// source_map 映射输入帧号并按首次出现去重：S 一帧可切多段，source_frames 的契约是
// “输入帧索引列表”；否则 source_id 会出现 "a.png+a.png"。
inline std::vector<int> collect_unique_source_indices(const StitchedPage& page,
                                                      std::span<const int> source_map) {
    std::vector<int> original_indices;
    original_indices.reserve(page.sources.size());
    for (const int position : page.sources) {
        if (position >= 0 && static_cast<std::size_t>(position) < source_map.size()) {
            original_indices.push_back(source_map[static_cast<std::size_t>(position)]);
        }
    }
    std::vector<int> unique_indices;
    unique_indices.reserve(original_indices.size());
    for (const int index : original_indices) {
        if (std::find(unique_indices.begin(), unique_indices.end(), index) ==
            unique_indices.end()) {
            unique_indices.push_back(index);
        }
    }
    return unique_indices;
}

// 评估模式：max_ui_cover 过高不再只 warning，标 degraded（人工 review 保持照常出图）。
inline void mark_degraded_report(const PurifyOptions& options, PurifiedSet& set) {
    bool degraded = false;
    for (const PurifyWarning& warning : set.report.warnings) {
        if (warning.code == "mask_high_coverage" && options.evaluation_mode) {
            degraded = true;
        }
    }
    if (degraded && options.evaluation_mode) {
        add_warning(set.report.warnings, "ui_cover_degraded",
                    "evaluation mode: UI mask coverage above max_ui_cover; page not reliable",
                    std::nullopt);
    }
    set.report.degraded = degraded;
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
                          std::vector<PurifyWarning>& warnings, const GrayImage* precomputed_gray) {
    if (page.image.empty()) {
        return;
    }
    const common::Rect page_rect{0, 0, page.image.width, page.image.height};
    common::Rect box;
    if (const auto found = detail::find_content_box(page.image, content_margin, precomputed_gray);
        found) {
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
                           const PurifyOptions& options, std::vector<PurifyWarning>& warnings,
                           const GrayImage* precomputed_gray) {
    PurifiedPage page;
    if (image.empty()) {
        return page;
    }
    if (!options.keep_page_mask) {
        // 页面级 mask 只服务 dump 证据；不要求时直接弃掉，不为全 0 的 W*H 再分配。
        mask = Mask{};
    }
    if (!mask.empty() && (mask.width != image.width || mask.height != image.height)) {
        mask = detail::resize_mask(mask, image.width, image.height);
    }
    page.image = std::move(image);
    page.mask = std::move(mask);
    page.seams = std::move(seams);
    page.source_id = std::move(source_id);
    page.system_origins = std::move(origins);
    // T4：page_max_side 不再缩放识别页；裁白边只平移坐标系，系统保留原生比例。
    crop_page_to_content(page, options.content_margin, warnings, precomputed_gray);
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

Result<void> append_stitched_pages(StitchOutput&& stitched, std::span<const int> source_map,
                                   const std::string& prefix, const PurifyOptions& options,
                                   const common::RowPlan& plan, PurifiedSet& set) {
    const int max_pages = detail::effective_max_pages(options.max_pages);
    bool truncated = false;
    for (StitchedPage& stitched_page : stitched.pages) {
        if (truncated) {
            break;
        }
        if (static_cast<int>(set.pages.size()) >= max_pages) {
            add_warning(set.report.warnings, "max_pages_exceeded",
                        "output pages truncated at max_pages=" + std::to_string(max_pages),
                        std::nullopt);
            truncated = true;
            break;
        }
        const std::vector<int> original_indices =
            collect_unique_source_indices(stitched_page, source_map);
        const std::string base_source_id = source_names_for_page(original_indices, options, prefix);
        PurifiedPage page =
            finalize_page(std::move(stitched_page.image), std::move(stitched_page.mask),
                          std::move(stitched_page.seams), std::move(stitched_page.system_origins),
                          base_source_id, options, set.report.warnings);
        if (page.image.empty()) {
            continue;
        }
        page.index = static_cast<int>(set.pages.size());
        page.source_frames = original_indices;
        int next_index = static_cast<int>(set.systems.size()) + 1;
        if (auto recognized =
                recognize_page(page, plan, options, next_index, set.report.warnings, set.systems);
            !recognized) {
            return recognized.error();
        }
        set.pages.push_back(std::move(page));
    }
    mark_degraded_report(options, set);
    return {};
}

} // namespace aiaomr::purify::detail
