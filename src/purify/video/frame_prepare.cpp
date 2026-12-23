#include "internal.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "../mask/overlay.hpp"
#include "../mask/ui.hpp"
#include "../normalize/color.hpp"
#include "../normalize/denoise.hpp"
#include "../warnings.hpp"

namespace aiaomr::purify::detail {

PreparedFrames prepare_frames(std::span<const common::Image> frames, const PurifyOptions& options,
                              std::vector<PurifyWarning>& warnings) {
    PreparedFrames prepared;
    const int max_side = effective_input_max_side(options);
    const double max_ui_cover = effective_max_ui_cover(options.max_ui_cover);
    // 逐帧掩码只服务两处：抹白/裁剪（由 rects 直接驱动）与 keep_page_mask / 行模式的
    // 页面证据或质量统计；都不需要时不落整张 W*H 掩码。
    const bool need_frame_mask =
        options.keep_page_mask || options.stitch_domain == StitchDomain::kVideoRow;
    prepared.images.reserve(frames.size());
    prepared.masks.reserve(frames.size());
    prepared.source_map.reserve(frames.size());
    for (std::size_t index = 0; index < frames.size(); ++index) {
        if (auto valid = common::validate_image(frames[index]); !valid) {
            add_warning(warnings, "frame_invalid",
                        "invalid frame " + std::to_string(index) +
                            " skipped: " + valid.error().message,
                        std::nullopt);
            ++prepared.dropped_frames;
            continue;
        }
        // 3 通道已满足 normalize_color 的输出格式（它只做整帧拷贝）：直接交给 downscale_rgb，
        // 未降采样时只拷贝一次；灰度输入才先归一为 RGB（降采样的灰度分支输出 1 通道）。
        common::Image frame;
        if (frames[index].channels == 3) {
            frame = downscale_rgb(frames[index], max_side);
        } else {
            auto rgb = normalize_color(frames[index]);
            if (!rgb) {
                add_warning(warnings, "frame_invalid",
                            "frame " + std::to_string(index) + " skipped: " + rgb.error().message,
                            std::nullopt);
                ++prepared.dropped_frames;
                continue;
            }
            frame = downscale_rgb(rgb.value(), max_side);
        }
        if (options.enable_denoise && !options.system_stitch) {
            median_denoise(frame);
        }
        UiMaskResult ui = detect_ui_mask(frame, need_frame_mask);
        if (ui.coverage > max_ui_cover) {
            add_warning(warnings, "mask_high_coverage",
                        "frame " + std::to_string(index) + " ui mask covers " +
                            std::to_string(ui.coverage) + " (> " + std::to_string(max_ui_cover) +
                            ")",
                        ui.bbox);
        }
        CleanFrame clean;
        if (options.clean_video_ui) {
            clean = clean_frame_ui(std::move(frame), std::move(ui.mask), std::move(ui.rects),
                                   options, static_cast<int>(index), warnings);
        } else {
            clean.image = std::move(frame);
            clean.mask = std::move(ui.mask);
        }
        prepared.images.push_back(std::move(clean.image));
        prepared.masks.push_back(std::move(clean.mask));
        prepared.source_map.push_back(static_cast<int>(index));
    }
    return prepared;
}

} // namespace aiaomr::purify::detail
