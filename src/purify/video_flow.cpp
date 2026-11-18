#include "video_flow.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "crop/content_box.hpp"
#include "internal/image_ops.hpp"
#include "internal/page_ops.hpp"
#include "mask/overlay.hpp"
#include "mask/ui.hpp"
#include "normalize/color.hpp"
#include "normalize/denoise.hpp"
#include "page_finalize.hpp"
#include "stitch/order.hpp"
#include "stitch/overlap.hpp"
#include "stitch/system.hpp"
#include "stitch/system.hpp"
#include "warnings.hpp"

namespace aiaomr::purify::detail {
namespace {

// UI 掩码只作无证据标记；拼页前把 UI 区域抹白，避免标题栏/播放器条参与 NCC 与拼接。
common::Image whiten_masked(const common::Image& image, const Mask& mask) {
    common::Image clean = image;
    if (mask.empty() || mask.width != image.width || mask.height != image.height) {
        return clean;
    }
    for (int y = 0; y < clean.height; ++y) {
        for (int x = 0; x < clean.width; ++x) {
            if (mask.at(x, y) == 0) {
                continue;
            }
            uint8_t* pixel = clean.pixel(x, y);
            for (int channel = 0; channel < clean.channels; ++channel) {
                pixel[channel] = 255;
            }
        }
    }
    return clean;
}

// 视频截图 UI 叠色（谱面本身是黑白）：黄色当前小节高亮、青/蓝播放头竖线、蓝色进度条。
// 这些像素按颜色抹白；半透明覆盖下的黑线/音符仍是暗色，不会被误删（V 专用）。
int suppress_video_color_ui(common::Image& image) {
    if (image.channels < 3) {
        return 0;
    }
    int removed = 0;
    for (int y = 0; y < image.height; ++y) {
        uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            const int r = pixel[0];
            const int g = pixel[1];
            const int b = pixel[2];
            // 阈值按视频实际叠色取（BGR 反推 RGB）：
            // - 黄色高亮底 R≈247,G≈246,B≈214；黄色高亮压暗线后是深黄褐色墨迹（需去色保留）；
            // - 播放线是淡青绿 R≈182,G≈194,B≈174；蓝色进度条 B 明显高。
            // 谱面黑白（R≈G≈B）不命中；半透明高亮下的黑线按"暗色去色"保留，不整体抹白。
            const int max_channel = std::max(r, std::max(g, b));
            const int min_channel = std::min(r, std::min(g, b));
            const int chroma = max_channel - min_channel;
            const int luminance = (r * 299 + g * 587 + b * 114) / 1000;
            const bool pale_yellow = r >= g - 2 && r - b >= 8 && g - b >= 6 && r > 170;
            const bool cyan_line = g - r >= 5 && b - r >= 2 && g > 150;
            const bool green_line = g - r >= 5 && g - b >= 10 && g > 150;
            const bool blue_bar = b - r >= 25 && b > 100 && b >= g;
            if (pale_yellow || cyan_line || green_line || blue_bar) {
                pixel[0] = 255;
                pixel[1] = 255;
                pixel[2] = 255;
                ++removed;
            } else if (chroma >= 12 && luminance < 150) {
                // 半透明黄色高亮覆盖谱面墨迹：深黄褐色（如 RGB 157,157,119）去色为中性灰，
                // 保留音符/线内容，避免留下彩色竖线或抹掉墨迹。
                pixel[0] = static_cast<uint8_t>(min_channel);
                pixel[1] = static_cast<uint8_t>(min_channel);
                pixel[2] = static_cast<uint8_t>(min_channel);
                ++removed;
            }
        }
    }
    return removed;
}

// 找非空白墨迹边界（行/列暗像素数 > 2），外扩 margin；全白返回空矩形。
common::Rect ink_bounds(const common::Image& image, int margin) {
    if (image.empty()) {
        return common::Rect{};
    }
    std::vector<int> row_ink(static_cast<std::size_t>(image.height), 0);
    std::vector<int> col_ink(static_cast<std::size_t>(image.width), 0);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            int luminance = pixel[0];
            if (image.channels >= 3) {
                luminance = (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000;
            }
            if (luminance < 210) {
                ++row_ink[static_cast<std::size_t>(y)];
                ++col_ink[static_cast<std::size_t>(x)];
            }
        }
    }
    int top = -1;
    int bottom = -1;
    int left = -1;
    int right = -1;
    for (int y = 0; y < image.height; ++y) {
        if (row_ink[static_cast<std::size_t>(y)] > 2) {
            if (top < 0) {
                top = y;
            }
            bottom = y;
        }
    }
    for (int x = 0; x < image.width; ++x) {
        if (col_ink[static_cast<std::size_t>(x)] > 2) {
            if (left < 0) {
                left = x;
            }
            right = x;
        }
    }
    if (top < 0 || left < 0) {
        return common::Rect{};
    }
    top = std::max(0, top - margin);
    bottom = std::min(image.height - 1, bottom + margin);
    left = std::max(0, left - margin);
    right = std::min(image.width - 1, right + margin);
    return common::Rect{left, top, right - left + 1, bottom - top + 1};
}

// 视频截图常见顶部标题栏/底部播放器：整行暗比例 >0.5 的连续边带直接裁掉（不依赖 UI mask 是否漏检）。
common::Rect edge_ui_bounds(const common::Image& image) {
    if (image.empty()) {
        return common::Rect{};
    }
    const auto dark_fraction = [&image](int y) {
        int dark = 0;
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            int luminance = pixel[0];
            if (image.channels >= 3) {
                luminance = (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000;
            }
            if (luminance < 70) {
                ++dark;
            }
        }
        return static_cast<double>(dark) / image.width;
    };
    int top = 0;
    const int top_limit = std::max(1, image.height / 7);
    while (top < top_limit && dark_fraction(top) > 0.30) {
        ++top;
    }
    int bottom = image.height;
    const int bottom_limit = image.height - image.height / 7;
    while (bottom > bottom_limit && dark_fraction(bottom - 1) > 0.30) {
        --bottom;
    }
    if (top >= bottom) {
        return common::Rect{};
    }
    return common::Rect{0, top, image.width, bottom - top};
}

}  // namespace

Result<PurifiedSet> purify_video(std::span<const common::Image> frames,
                                 const PurifyOptions& options) {
    PurifiedSet set;
    set.report.cls = PurifyClass::kV;
    set.report.input_frames = static_cast<int>(frames.size());
    const int max_side = effective_max_side(options.max_side_px);
    const double max_ui_cover = effective_max_ui_cover(options.max_ui_cover);
    std::vector<common::Image> normalized;
    std::vector<Mask> masks;
    std::vector<int> source_map;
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
        common::Image frame = downscale_rgb(rgb.value(), max_side);
        if (options.enable_denoise && !options.system_stitch) {
            median_denoise(frame);
        }
        if (options.clean_video_ui && options.suppress_color_ui) {
            // 黄色小节高亮/青蓝播放线/蓝色进度条不是谱面内容：先按颜色抹白，避免被当成
            // 竖线参与小节切分（yuai 的播放头曾把高亮小节切成两段）。
            suppress_video_color_ui(frame);
        }
        UiMaskResult ui = detect_ui_mask(frame);
        if (ui.coverage > max_ui_cover) {
            add_warning(set.report.warnings, "mask_high_coverage",
                        "frame " + std::to_string(index) + " ui mask covers " +
                            std::to_string(ui.coverage) + " (> " +
                            std::to_string(max_ui_cover) + ")",
                        mask_bbox(ui.mask));
        }

        common::Image clean = frame;
        Mask clean_mask = ui.mask;
        if (options.clean_video_ui) {
            // 视频截图适配：先按整行暗比例裁掉标题栏/播放器边带，再抹白 UI mask，
            // 然后裁到内容/墨迹边界，让帧的上/下边缘就是乐谱内容，重叠搜索才有意义。
            const common::Rect edge = edge_ui_bounds(frame);
            if (!edge.empty() && (edge.y > 0 || edge.y1() < frame.height)) {
                frame = crop_image(frame, edge);
                ui.mask = crop_mask(ui.mask, edge);
            }
            clean = whiten_masked(frame, ui.mask);
            clean_mask = ui.mask;
            auto content = find_content_box(clean, options.content_margin);
            if (!content) {
                add_warning(set.report.warnings, "content_not_found",
                            "frame " + std::to_string(index) +
                                " has no detectable content; kept full frame",
                            std::nullopt);
            } else {
                const common::Rect content_rect =
                    options.system_stitch
                        ? common::Rect{0, content.value().y, clean.width,
                                       content.value().height}
                        : content.value();
                clean = crop_image(clean, content_rect);
                clean_mask = crop_mask(clean_mask, content_rect);
            }
            const common::Rect ink = ink_bounds(clean, 4);
            if (!ink.empty() && (ink.width < clean.width || ink.height < clean.height)) {
                const common::Rect ink_rect =
                    options.system_stitch ? common::Rect{0, ink.y, clean.width, ink.height}
                                          : ink;
                clean = crop_image(clean, ink_rect);
                clean_mask = crop_mask(clean_mask, ink_rect);
            }
        }


        normalized.push_back(std::move(clean));
        masks.push_back(std::move(clean_mask));
        source_map.push_back(static_cast<int>(index));
    }
    if (normalized.empty()) {
        return common::make_error(common::ErrorCode::kImageInvalid,
                                  "no valid frames to purify");
    }
    StitchOutput stitched;
    if (options.system_stitch) {
        stitched = stitch_systems(normalized, masks, options);
        if (stitched.pages.empty()) {
            add_warning(set.report.warnings, "system_stitch_fallback",
                        "system-band stitching failed; falling back to full-frame stitching",
                        std::nullopt);
            std::vector<int> identity(normalized.size());
            for (std::size_t index = 0; index < identity.size(); ++index) {
                identity[index] = static_cast<int>(index);
            }
            stitched = stitch_sequence(normalized, masks, identity, options);
        }
    } else {
        FrameOrderResult ordered = order_and_dedupe(normalized, options, true);
        append_warnings(set.report.warnings, ordered.warnings);
        set.report.dropped_frames += ordered.dropped_frames;
        stitched = stitch_sequence(normalized, masks, ordered.order, options);
    }
    append_warnings(set.report.warnings, stitched.warnings);
    append_stitched_pages(stitched, source_map, "frame_", options, set);

    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no pages produced from video frames");
    }
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

}  // namespace aiaomr::purify::detail