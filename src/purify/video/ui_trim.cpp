#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../crop/content_box.hpp"
#include "../mask/overlay.hpp"
#include "../warnings.hpp"

namespace aiaomr::purify::detail {

CleanFrame clean_frame_ui(common::Image frame, Mask mask, const PurifyOptions& options,
                          int frame_index, std::vector<PurifyWarning>& warnings) {
    // 视频截图适配：先按整行暗比例裁掉标题栏/播放器边带，再抹白 UI mask，
    // 然后裁到内容/墨迹边界，让帧的上/下边缘就是乐谱内容，重叠搜索才有意义。
    const common::Rect edge = edge_ui_bounds(frame);
    if (!edge.empty() && (edge.y > 0 || edge.y1() < frame.height)) {
        frame = crop_image(frame, edge);
        mask = crop_mask(mask, edge);
    }
    common::Image clean = whiten_masked(frame, mask);
    Mask clean_mask = mask;
    // 抹掉半透明彩色叠加（小节高亮/播放头）：灰度上接近纸白，但带色；
    // 不抹的话会整块留在拼页上（vuai 7-8 / 26-27、stay 5-6 / 24 实测）。
    const int tint_pixels = wipe_tint_overlays(clean);
    // 有序 V 前置清理（默认关，旧 V 单元保持逐字节）：UI profile + music ROI。
    if (options.music_roi_trim && options.stitch_domain == StitchDomain::kOrderedSequence) {
        // UI profile（整行暗条 + 彩色 overlay）只抹白/掩码，不裁音乐行。
        const UiProfile ui_profile = detect_ui_profile(frame);
        int ui_profile_pixels = 0;
        if (clean.width == frame.width && clean.height == frame.height) {
            for (int row = 0; row < clean.height; ++row) {
                const bool row_ui = ui_profile.row_ui[static_cast<std::size_t>(row)] != 0;
                for (int x = 0; x < clean.width; ++x) {
                    const std::size_t offset = static_cast<std::size_t>(row) * clean.width + x;
                    if (!row_ui && ui_profile.pixel_ui[offset] == 0) {
                        continue;
                    }
                    uint8_t* pixel = clean.pixel(x, row);
                    for (int channel = 0; channel < clean.channels; ++channel) {
                        pixel[channel] = 255;
                    }
                    if (clean_mask.width == clean.width && clean_mask.height == clean.height) {
                        clean_mask.bits[clean_mask.index(x, row)] = 1;
                    }
                    ++ui_profile_pixels;
                }
            }
        }
        if (ui_profile_pixels > 0) {
            add_warning(warnings, "ui_profile_masked",
                        "frame " + std::to_string(frame_index) + ": masked " +
                            std::to_string(ui_profile_pixels) +
                            " px of row/colored UI overlay (no music rows cut)",
                        std::nullopt);
        }
        // music ROI trim：只在有序 V（ordered_sequence）且开关开启时生效；ROI 外有明显
        // 非音乐墨迹（标题/播放器/网页 UI）才裁，干净输入回退 content box（逐字节不变）。
        int roi_spacing = 0;
        int roi_outside_ink = 0;
        const common::Rect music_roi = detect_music_roi_impl(clean, &roi_spacing, &roi_outside_ink);
        const long min_outside_ink =
            std::max<long>(200, static_cast<long>(clean.width) * clean.height / 700);
        if (!music_roi.empty() && roi_spacing > 0 && roi_outside_ink >= min_outside_ink) {
            clean = crop_image(clean, music_roi);
            clean_mask = crop_mask(clean_mask, music_roi);
            add_warning(warnings, "music_roi_trimmed",
                        "frame " + std::to_string(frame_index) + ": music ROI y=[" +
                            std::to_string(music_roi.y) + "," + std::to_string(music_roi.y1()) +
                            ") of " + std::to_string(frame.height) +
                            " (spacing=" + std::to_string(roi_spacing) +
                            " px, outside ink=" + std::to_string(roi_outside_ink) + ")",
                        std::nullopt);
        }
    }
    if (tint_pixels > 0) {
        add_warning(warnings, "tint_overlay_removed",
                    "frame " + std::to_string(frame_index) + ": wiped " +
                        std::to_string(tint_pixels) + " tinted pixels",
                    std::nullopt);
    }
    auto content = find_content_box(clean, options.content_margin);
    if (!content) {
        add_warning(warnings, "content_not_found",
                    "frame " + std::to_string(frame_index) +
                        " has no detectable content; kept full frame",
                    std::nullopt);
    } else {
        const common::Rect content_rect =
            options.system_stitch
                ? common::Rect{0, content.value().y, clean.width, content.value().height}
                : content.value();
        clean = crop_image(clean, content_rect);
        clean_mask = crop_mask(clean_mask, content_rect);
    }
    const common::Rect ink = ink_bounds(clean, 4);
    if (!ink.empty() && (ink.width < clean.width || ink.height < clean.height)) {
        const common::Rect ink_rect =
            options.system_stitch ? common::Rect{0, ink.y, clean.width, ink.height} : ink;
        clean = crop_image(clean, ink_rect);
        clean_mask = crop_mask(clean_mask, ink_rect);
    }
    return CleanFrame{std::move(clean), std::move(clean_mask)};
}

} // namespace aiaomr::purify::detail
