#include "scroll_flow.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "internal/image_ops.hpp"
#include "internal/page_ops.hpp"
#include "mask/overlay.hpp"
#include "mask/ui.hpp"
#include "normalize/color.hpp"
#include "normalize/denoise.hpp"
#include "page_finalize.hpp"
#include "stitch/order.hpp"
#include "stitch/overlap.hpp"
#include "warnings.hpp"

namespace aiaomr::purify::detail {

namespace {

// 去掉固定页眉/页脚/滚动条；找不到时返回整图矩形。
common::Rect scroll_content_rect(const common::Image& image, const Mask& mask) {
    const common::Rect full{0, 0, image.width, image.height};
    if (image.width <= 0 || image.height <= 0 || mask.empty()) {
        return full;
    }
    const double scale_x = static_cast<double>(mask.width) / image.width;
    const double scale_y = static_cast<double>(mask.height) / image.height;
    int top = 0;
    int bottom = image.height;
    int left = 0;
    int right = image.width;
    const auto row_masked = [&](int y) {
        const int mask_y = std::clamp(static_cast<int>(y * scale_y), 0, mask.height - 1);
        int marked = 0;
        for (int x = 0; x < mask.width; ++x) {
            if (mask.at(x, mask_y) != 0) {
                ++marked;
            }
        }
        return static_cast<double>(marked) / mask.width;
    };
    const auto col_masked = [&](int x) {
        const int mask_x = std::clamp(static_cast<int>(x * scale_x), 0, mask.width - 1);
        int marked = 0;
        for (int y = 0; y < mask.height; ++y) {
            if (mask.at(mask_x, y) != 0) {
                ++marked;
            }
        }
        return static_cast<double>(marked) / mask.height;
    };
    while (top < bottom && row_masked(top) > 0.5) {
        ++top;
    }
    while (bottom > top && row_masked(bottom - 1) > 0.5) {
        --bottom;
    }
    while (left < right && col_masked(left) > 0.5) {
        ++left;
    }
    while (right > left && col_masked(right - 1) > 0.5) {
        --right;
    }
    if (right - left < 8 || bottom - top < 8) {
        return full;
    }
    return common::Rect{left, top, right - left, bottom - top};
}

} // namespace

Result<PurifiedSet> purify_scroll(std::span<const common::Image> frames,
                                  const PurifyOptions& options, const common::RowPlan& plan) {
    PurifiedSet set;
    set.report.cls = PurifyClass::kS;
    set.report.input_frames = static_cast<int>(frames.size());
    const int max_side = effective_input_max_side(options);
    const double max_ui_cover = effective_max_ui_cover(options.max_ui_cover);
    const double min_overlap = effective_min_overlap(options.min_overlap);
    const double split_overlap = std::clamp(kScrollSplitOverlap, min_overlap, 0.40);
    for (std::size_t index = 0; index < frames.size(); ++index) {
        if (auto valid = common::validate_image(frames[index]); !valid) {
            add_warning(set.report.warnings, "frame_invalid",
                        "invalid frame " + std::to_string(index) + " skipped: " +
                            valid.error().message,
                        std::nullopt);
            ++set.report.dropped_frames;
            continue;
        }
        auto rgb = normalize_color(frames[index]);
        if (!rgb) {
            add_warning(set.report.warnings, "frame_invalid",
                        "frame " + std::to_string(index) + " skipped: " + rgb.error().message,
                        std::nullopt);
            ++set.report.dropped_frames;
            continue;
        }
        common::Image frame = rgb.take();
        // 长图的宽度无法靠切段解决：先按最长边降采样。
        if (frame.width > max_side) {
            const int height = std::max(
                1, static_cast<int>(std::lround(static_cast<double>(frame.height) *
                                                static_cast<double>(max_side) /
                                                static_cast<double>(frame.width))));
            frame = resize_rgb(frame, max_side, height);
        }
        if (options.enable_denoise) {
            median_denoise(frame);
        }
        UiMaskResult ui = detect_ui_mask(frame);
        if (ui.coverage > max_ui_cover) {
            add_warning(set.report.warnings, "mask_high_coverage",
                        "scroll frame " + std::to_string(index) + " ui mask covers " +
                            std::to_string(ui.coverage) + " (> " +
                            std::to_string(max_ui_cover) + ")",
                        mask_bbox(ui.mask));
        }
        const common::Rect scroll = scroll_content_rect(frame, ui.mask);
        common::Image content = crop_image(frame, scroll);
        Mask content_mask = crop_mask(ui.mask, scroll);
        if (content.empty()) {
            add_warning(set.report.warnings, "content_not_found",
                        "scroll frame " + std::to_string(index) +
                            " has no scrollable content; skipped",
                        std::nullopt);
            continue;
        }
        std::vector<common::Image> segments;
        std::vector<Mask> segment_masks;
        // source_map 从“段下标”映射到“输入帧下标”：S 的一帧会切多段，
        // 段不是输入帧；此前塞段号会让 page.source_frames/source_id 失真。
        std::vector<int> segment_ids;
        const int window = std::max(32, max_side);
        if (content.height <= window) {
            segments.push_back(std::move(content));
            segment_masks.push_back(std::move(content_mask));
            segment_ids.push_back(static_cast<int>(index));
        } else {
            // 均分重叠窗口：保证每段高 <= max_side，且重叠比例稳定落在 [min_overlap, 0.40]。
            // n 由 H = h * (n - r*(n-1)) 反解，避免最后一段过短导致重叠比例超过 40%。
            const double height = static_cast<double>(content.height);
            const double needed = (height / static_cast<double>(window) - split_overlap) /
                                  (1.0 - split_overlap);
            const int segment_count = std::max(2, static_cast<int>(std::ceil(needed)));
            int segment_height = std::max(
                1, static_cast<int>(std::lround(height / (segment_count -
                                                          split_overlap * (segment_count - 1)))));
            segment_height = std::min(segment_height, window);
            const int overlap_rows = std::clamp(
                static_cast<int>(std::lround(split_overlap * segment_height)), 1,
                std::max(1, segment_height - 1));
            const int step = std::max(1, segment_height - overlap_rows);
            for (int segment_index = 0; segment_index < segment_count; ++segment_index) {
                int start = segment_index * step;
                if (segment_index == segment_count - 1) {
                    start = std::max(0, content.height - segment_height);
                }
                start = std::min(start, std::max(0, content.height - 1));
                const int segment_h = std::min(segment_height, content.height - start);
                if (segment_h <= 0) {
                    break;
                }
                const common::Rect segment_rect{0, start, content.width, segment_h};
                segments.push_back(crop_image(content, segment_rect));
                segment_masks.push_back(crop_mask(content_mask, segment_rect));
                segment_ids.push_back(static_cast<int>(index));
                if (start + segment_h >= content.height) {
                    break;
                }
            }
        }
        FrameOrderResult ordered = order_and_dedupe(segments, options, false);
        append_warnings(set.report.warnings, ordered.warnings);
        // S 的 order 是段序；段去重不是丢输入帧，不累加到 report.dropped_frames。
        StitchOutput stitched = stitch_sequence(segments, segment_masks, ordered.order, options);
        append_warnings(set.report.warnings, stitched.warnings);
        if (auto appended = append_stitched_pages(std::move(stitched), segment_ids, "segment_",
                                                   options, plan, set);
            !appended) {
            return appended.error();
        }
    }
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no pages produced from scroll image");
    }
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

}  // namespace aiaomr::purify::detail
