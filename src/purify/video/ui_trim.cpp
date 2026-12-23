#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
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
namespace {

// V 清理的裁剪都保留整宽（edge/内容框/墨迹框在 system_stitch 下只裁行）：就地搬移行并截断，
// 省掉 crop_image/crop_mask 每次的整帧分配与拷贝；非整宽/越界矩形仍走原裁剪。
void crop_rows(common::Image& image, const common::Rect& rect) {
    if (rect.x == 0 && rect.width == image.width && rect.y >= 0 && rect.height > 0 &&
        rect.y + rect.height <= image.height) {
        if (rect.y != 0) {
            const std::size_t row_bytes = image.stride();
            std::memmove(image.pixels.data(),
                         image.pixels.data() + static_cast<std::size_t>(rect.y) * row_bytes,
                         static_cast<std::size_t>(rect.height) * row_bytes);
        }
        image.height = rect.height;
        image.pixels.resize(static_cast<std::size_t>(rect.height) * image.stride());
        return;
    }
    image = crop_image(image, rect);
}

void crop_rows(Mask& mask, const common::Rect& rect) {
    if (rect.x == 0 && rect.width == mask.width && rect.y >= 0 && rect.height > 0 &&
        rect.y + rect.height <= mask.height) {
        if (rect.y != 0) {
            std::memmove(mask.bits.data(),
                         mask.bits.data() + static_cast<std::size_t>(rect.y) * mask.width,
                         static_cast<std::size_t>(rect.height) * mask.width);
        }
        mask.height = rect.height;
        mask.bits.resize(static_cast<std::size_t>(rect.height) * mask.width);
        return;
    }
    mask = crop_mask(mask, rect);
}

// UI 掩码矩形随同样裁剪平移/夹取（掩码矩形都是整宽行带或整高列带，交集仍是矩形）。
void crop_mask_rects(std::vector<common::Rect>& rects, const common::Rect& crop) {
    std::size_t kept = 0;
    for (const common::Rect& rect : rects) {
        const common::Rect clipped = common::intersect(rect, crop);
        if (clipped.empty()) {
            continue;
        }
        rects[kept++] =
            common::Rect{clipped.x - crop.x, clipped.y - crop.y, clipped.width, clipped.height};
    }
    rects.resize(kept);
}

// 掩码矩形并集直接抹白：与先逐位填整张掩码再扫描改写是同一批像素。
void whiten_mask_rects(common::Image& image, const std::vector<common::Rect>& rects) {
    for (const common::Rect& rect : rects) {
        const std::size_t row_bytes = static_cast<std::size_t>(rect.width) * image.channels;
        for (int y = rect.y; y < rect.y1(); ++y) {
            uint8_t* pixel = image.row(y) + static_cast<std::size_t>(rect.x) * image.channels;
            std::memset(pixel, 255, row_bytes);
        }
    }
}

} // namespace

CleanFrame clean_frame_ui(common::Image frame, Mask mask, std::vector<common::Rect> mask_rects,
                          const PurifyOptions& options, int frame_index,
                          std::vector<PurifyWarning>& warnings) {
    // 视频截图适配：先按整行暗比例裁掉标题栏/播放器边带，再抹白 UI mask，
    // 然后裁到内容/墨迹边界，让帧的上/下边缘就是乐谱内容，重叠搜索才有意义。
    const common::Rect edge = edge_ui_bounds(frame);
    if (!edge.empty() && (edge.y > 0 || edge.y1() < frame.height)) {
        crop_rows(frame, edge);
        crop_rows(mask, edge);
        crop_mask_rects(mask_rects, edge);
    }
    // UI profile 判的是抹白/去色前的帧：与原先在独立帧副本上计算时输入相同，故先算再原地清理。
    const bool use_ui_profile =
        options.music_roi_trim && options.stitch_domain == StitchDomain::kOrderedSequence;
    UiProfile ui_profile;
    if (use_ui_profile) {
        ui_profile = detect_ui_profile(frame);
    }
    whiten_mask_rects(frame, mask_rects);
    // 抹掉半透明彩色叠加（小节高亮/播放头）：灰度上接近纸白，但带色；
    // 不抹的话会整块留在拼页上（vuai 7-8 / 26-27、stay 5-6 / 24 实测）。
    const int tint_pixels = wipe_tint_overlays(frame);
    common::Image clean = std::move(frame);
    Mask clean_mask = std::move(mask);
    // 有序 V 前置清理（默认关，旧 V 单元保持逐字节）：UI profile + music ROI。
    if (use_ui_profile) {
        // UI profile（整行暗条 + 彩色 overlay）只抹白/掩码，不裁音乐行。
        int ui_profile_pixels = 0;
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
            crop_rows(clean, music_roi);
            crop_rows(clean_mask, music_roi);
            crop_mask_rects(mask_rects, music_roi);
            add_warning(warnings, "music_roi_trimmed",
                        "frame " + std::to_string(frame_index) + ": music ROI y=[" +
                            std::to_string(music_roi.y) + "," + std::to_string(music_roi.y1()) +
                            ") of " + std::to_string(clean.height) +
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
        crop_rows(clean, content_rect);
        crop_rows(clean_mask, content_rect);
        crop_mask_rects(mask_rects, content_rect);
    }
    const common::Rect ink = ink_bounds(clean, 4);
    if (!ink.empty() && (ink.width < clean.width || ink.height < clean.height)) {
        const common::Rect ink_rect =
            options.system_stitch ? common::Rect{0, ink.y, clean.width, ink.height} : ink;
        crop_rows(clean, ink_rect);
        crop_rows(clean_mask, ink_rect);
        crop_mask_rects(mask_rects, ink_rect);
    }
    return CleanFrame{std::move(clean), std::move(clean_mask)};
}

} // namespace aiaomr::purify::detail
