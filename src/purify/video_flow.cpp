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

// 半透明彩色叠加（小节高亮、播放头）在灰度上接近纸白，通道差却很明显。
// 不能直接涂白：高亮下面的谱线也会被涂掉；改成去色（三通道取最大），
// 纸白回到 245 左右、被压亮的谱线仍保留为浅灰线。
int wipe_tint_overlays(common::Image& image) {
    if (image.empty() || image.channels != 3) {
        return 0;
    }
    constexpr int kMinChroma = 24;    // max-min 通道差：低于它认为是灰/白
    constexpr int kMinBright = 120;   // 最小通道：低于它认为是墨迹
    int wiped = 0;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            const int r = pixel[0];
            const int g = pixel[1];
            const int b = pixel[2];
            const int maxc = std::max({r, g, b});
            const int minc = std::min({r, g, b});
            if (maxc - minc < kMinChroma || minc < kMinBright) {
                continue;
            }
            pixel[0] = static_cast<uint8_t>(maxc);
            pixel[1] = static_cast<uint8_t>(maxc);
            pixel[2] = static_cast<uint8_t>(maxc);
            ++wiped;
        }
    }
    return wiped;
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

// 旧 Python 版 detection_gray：彩色像素（通道极差 > 40）不参与谱线/行检测，视为白底，
// 避免高亮/播放头/彩色按钮干扰线组检测。这里只用于 ROI 检测，不改输出像素。
GrayImage detection_gray(const common::Image& image) {
    GrayImage gray;
    gray.width = image.width;
    gray.height = image.height;
    gray.pixels.assign(static_cast<std::size_t>(image.width) * image.height, 255);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            const int red = pixel[0];
            const int green = image.channels >= 3 ? pixel[1] : red;
            const int blue = image.channels >= 3 ? pixel[2] : red;
            const int maxc = std::max({red, green, blue});
            const int minc = std::min({red, green, blue});
            if (maxc - minc > 40) {
                continue;   // 彩色 UI/高亮：检测时当白底
            }
            const int luminance = (red * 299 + green * 587 + blue * 114) / 1000;
            if (luminance < 160) {
                gray.pixels[static_cast<std::size_t>(y) * image.width + x] =
                    static_cast<uint8_t>(luminance);
            }
        }
    }
    return gray;
}

// UI profile（旧 Python class5.ui_profile 的思路）：整行暗均值条（标题/状态/播放器条）+
// 彩色 overlay 只作“无证据”UI，不属于音乐内容；仅用于 ROI 内抹白/掩码，不裁穿音乐行。
struct UiProfile {
    std::vector<uint8_t> row_ui;   // 每行 1=整行 UI 条
    std::vector<uint8_t> pixel_ui; // 每个像素 1=彩色 overlay
};

UiProfile detect_ui_profile(const common::Image& image) {
    UiProfile profile;
    profile.row_ui.assign(static_cast<std::size_t>(image.height), 0);
    profile.pixel_ui.assign(static_cast<std::size_t>(image.width) * image.height, 0);
    int dark_rows = 0;
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        long sum = 0;
        int dark = 0;
        int colored = 0;
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            const int red = pixel[0];
            const int green = image.channels >= 3 ? pixel[1] : red;
            const int blue = image.channels >= 3 ? pixel[2] : red;
            const int maxc = std::max({red, green, blue});
            const int minc = std::min({red, green, blue});
            const int luminance = (red * 299 + green * 587 + blue * 114) / 1000;
            sum += luminance;
            if (luminance < 90) {
                ++dark;
            }
            if (maxc - minc > 40) {
                ++colored;
                profile.pixel_ui[static_cast<std::size_t>(y) * image.width + x] = 1;
            }
        }
        const double mean = static_cast<double>(sum) / std::max(1, image.width);
        const double dark_fraction =
            static_cast<double>(dark) / std::max(1, image.width);
        // 整行暗均值 + 高暗像素比例：标题/状态/播放器条；单条谱线行均值仍接近白。
        if (mean < 70.0 && dark_fraction > 0.5) {
            profile.row_ui[static_cast<std::size_t>(y)] = 1;
            ++dark_rows;
        }
    }
    (void)dark_rows;
    return profile;
}

// music ROI：用 detection-gray 的水平线组（staff 5 线组 / TAB 4-6 线组）找第一/最后音乐行 band；
// ROI = first_band_top - margin .. last_band_bottom + margin，margin 用线距（deg）比例。
// 检测不到线组、ROI 过小、或 ROI 外没有明显非音乐墨迹时返回空（调用方回退 content box）。
common::Rect detect_music_roi_impl(const common::Image& image, int* spacing_out,
                                   int* outside_ink_out) {
    if (spacing_out != nullptr) {
        *spacing_out = 0;
    }
    if (outside_ink_out != nullptr) {
        *outside_ink_out = 0;
    }
    if (image.empty() || image.width < 32 || image.height < 64) {
        return common::Rect{};
    }
    const GrayImage gray = detection_gray(image);
    std::vector<int> row_dark(static_cast<std::size_t>(image.height), 0);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = gray.pixels.data() + static_cast<std::size_t>(y) * gray.width;
        for (int x = 0; x < image.width; ++x) {
            row_dark[static_cast<std::size_t>(y)] += row[x] < 160 ? 1 : 0;
        }
    }
    struct LineRun {
        int top{0};
        int bottom{0};
        int center{0};
    };
    std::vector<LineRun> lines;
    const int max_run = std::max(6, image.height / 400);
    int y = 0;
    while (y < image.height) {
        if (static_cast<double>(row_dark[static_cast<std::size_t>(y)]) /
                image.width < 0.45) {
            ++y;
            continue;
        }
        int end = y;
        while (end < image.height &&
               static_cast<double>(row_dark[static_cast<std::size_t>(end)]) /
                       image.width >= 0.45) {
            ++end;
        }
        if (end - y <= max_run) {
            lines.push_back(LineRun{y, end - 1, (y + end - 1) / 2});
        }
        y = end;
    }
    if (lines.size() < 4) {
        return common::Rect{};
    }
    int thickness_sum = 0;
    for (const LineRun& line : lines) {
        thickness_sum += line.bottom - line.top + 1;
    }
    const int thickness =
        std::max(1, thickness_sum / static_cast<int>(lines.size()));
    std::vector<int> accepted_spacings;
    int first_top = -1;
    int last_bottom = -1;
    for (std::size_t index = 0; index + 3 < lines.size(); ++index) {
        for (int count : {5, 6, 4}) {
            if (index + static_cast<std::size_t>(count) > lines.size()) {
                continue;
            }
            std::vector<int> gaps;
            for (int offset = 1; offset < count; ++offset) {
                gaps.push_back(lines[index + static_cast<std::size_t>(offset)].center -
                               lines[index + static_cast<std::size_t>(offset - 1)].center);
            }
            std::vector<int> sorted_gaps = gaps;
            std::sort(sorted_gaps.begin(), sorted_gaps.end());
            const int median_gap = sorted_gaps[sorted_gaps.size() / 2];
            if (median_gap < std::max(3 * thickness, 4) ||
                median_gap > std::max(8, image.height / 12)) {
                continue;
            }
            bool uniform = true;
            for (const int gap : gaps) {
                if (gap < median_gap * 3 / 4 || gap > median_gap * 5 / 4) {
                    uniform = false;
                    break;
                }
            }
            if (!uniform) {
                continue;
            }
            accepted_spacings.push_back(median_gap);
            const int top = lines[index].top;
            const int bottom = lines[index + static_cast<std::size_t>(count) - 1].bottom;
            if (first_top < 0 || top < first_top) {
                first_top = top;
            }
            if (bottom > last_bottom) {
                last_bottom = bottom;
            }
        }
    }
    if (first_top < 0 || accepted_spacings.empty()) {
        return common::Rect{};
    }
    std::sort(accepted_spacings.begin(), accepted_spacings.end());
    const int spacing = accepted_spacings[accepted_spacings.size() / 2];
    const int margin_top = std::max(2 * thickness, 2 * spacing);
    const int margin_bottom = std::max(2 * thickness, 3 * spacing / 2);
    const int top = std::max(0, first_top - margin_top);
    const int bottom = std::min(image.height, last_bottom + margin_bottom);
    if (bottom - top < image.height / 4) {
        return common::Rect{};
    }
    common::Rect roi{0, top, image.width, bottom - top};
    int outside_dark = 0;
    for (int row = 0; row < image.height; ++row) {
        if (row >= roi.y && row < roi.y1()) {
            continue;
        }
        outside_dark += row_dark[static_cast<std::size_t>(row)];
    }
    if (spacing_out != nullptr) {
        *spacing_out = spacing;
    }
    if (outside_ink_out != nullptr) {
        *outside_ink_out = outside_dark;
    }
    return roi;
}

}  // namespace

common::Rect detect_music_roi(const common::Image& image, int* spacing_out,
                              int* outside_ink_out) {
    return detect_music_roi_impl(image, spacing_out, outside_ink_out);
}

Result<PurifiedSet> purify_video(std::span<const common::Image> frames,
                                 const recognition::ImageProfile& profile,
                                 const PurifyOptions& options) {
    PurifiedSet set;
    set.report.cls = PurifyClass::kV;
    set.report.input_frames = static_cast<int>(frames.size());
    const int max_side = effective_input_max_side(options);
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
            // 抹掉半透明彩色叠加（小节高亮/播放头）：灰度上接近纸白，但带色；
            // 不抹的话会整块留在拼页上（vuai 7-8 / 26-27、stay 5-6 / 24 实测）。
            const int tint_pixels = wipe_tint_overlays(clean);
            // 有序 V 前置清理（默认关，旧 V 单元保持逐字节）：UI profile + music ROI。
            if (options.music_roi_trim &&
                options.stitch_domain == StitchDomain::kOrderedSequence) {
            // UI profile（整行暗条 + 彩色 overlay）只抹白/掩码，不裁音乐行。
            const UiProfile ui_profile = detect_ui_profile(frame);
            int ui_profile_pixels = 0;
            if (clean.width == frame.width && clean.height == frame.height) {
                for (int row = 0; row < clean.height; ++row) {
                    const bool row_ui =
                        ui_profile.row_ui[static_cast<std::size_t>(row)] != 0;
                    for (int x = 0; x < clean.width; ++x) {
                        const std::size_t offset =
                            static_cast<std::size_t>(row) * clean.width + x;
                        if (!row_ui && ui_profile.pixel_ui[offset] == 0) {
                            continue;
                        }
                        uint8_t* pixel = clean.pixel(x, row);
                        for (int channel = 0; channel < clean.channels; ++channel) {
                            pixel[channel] = 255;
                        }
                        if (clean_mask.width == clean.width &&
                            clean_mask.height == clean.height) {
                            clean_mask.bits[clean_mask.index(x, row)] = 1;
                        }
                        ++ui_profile_pixels;
                    }
                }
            }
            if (ui_profile_pixels > 0) {
                add_warning(set.report.warnings, "ui_profile_masked",
                            "frame " + std::to_string(index) + ": masked " +
                                std::to_string(ui_profile_pixels) +
                                " px of row/colored UI overlay (no music rows cut)",
                            std::nullopt);
            }
            // music ROI trim：只在有序 V（ordered_sequence）且开关开启时生效；ROI 外有明显
            // 非音乐墨迹（标题/播放器/网页 UI）才裁，干净输入回退 content box（逐字节不变）。
            if (options.music_roi_trim &&
                options.stitch_domain == StitchDomain::kOrderedSequence) {
                int roi_spacing = 0;
                int roi_outside_ink = 0;
                const common::Rect music_roi =
                    detect_music_roi_impl(clean, &roi_spacing, &roi_outside_ink);
                const long min_outside_ink =
                    std::max<long>(200, static_cast<long>(clean.width) * clean.height / 700);
                if (!music_roi.empty() && roi_spacing > 0 &&
                    roi_outside_ink >= min_outside_ink) {
                    clean = crop_image(clean, music_roi);
                    clean_mask = crop_mask(clean_mask, music_roi);
                    add_warning(set.report.warnings, "music_roi_trimmed",
                                "frame " + std::to_string(index) + ": music ROI y=[" +
                                    std::to_string(music_roi.y) + "," +
                                    std::to_string(music_roi.y1()) + ") of " +
                                    std::to_string(frame.height) + " (spacing=" +
                                    std::to_string(roi_spacing) + " px, outside ink=" +
                                    std::to_string(roi_outside_ink) + ")",
                                std::nullopt);
                }
            }
            }  // music_roi_trim + ordered_sequence
            if (tint_pixels > 0) {
                add_warning(set.report.warnings, "tint_overlay_removed",
                            "frame " + std::to_string(index) + ": wiped " +
                                std::to_string(tint_pixels) + " tinted pixels",
                            std::nullopt);
            }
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
    std::string stitch_assembly_json;
    // recognition 行结构声明进 stitch（string_count / rows）：0=未声明，stitch 回退 fragment
    // 统计，不默认 4 弦。
    PurifyOptions stitch_options = options;
    if (profile.string_count > 0) {
        stitch_options.declared_tab_strings = profile.string_count;
    }
    int declared_staff_rows = 0;
    for (const common::RowKind kind : profile.rows) {
        if (kind == common::RowKind::kStaff) {
            ++declared_staff_rows;
        }
    }
    if (declared_staff_rows > 0) {
        stitch_options.declared_staff_lines = declared_staff_rows * 5;
    }

    StitchOutput stitched;
    if (options.system_stitch) {
        if (stitched.pages.empty()) {
        stitched = stitch_systems(normalized, masks, stitch_options);
            stitch_assembly_json = stitched.assembly_json;
        }
        if (stitched.pages.empty()) {
            add_warning(set.report.warnings, "system_stitch_fallback",
                        "system-band stitching failed; falling back to full-frame stitching",
                        std::nullopt);
            std::vector<int> identity(normalized.size());
            for (std::size_t index = 0; index < identity.size(); ++index) {
                identity[index] = static_cast<int>(index);
            }
            stitched = stitch_sequence(normalized, masks, identity, options);
            stitch_assembly_json.clear();
        }
    } else {
        // 整帧路径：帧序由调用方给定（V 的捕获顺序 = 自上而下），只做相邻去重、不重排。
        // 重排是启发式，在周期谱面上会给出“看起来更好”的错误顺序，宁可不做。
        FrameOrderResult ordered = order_and_dedupe(normalized, options, /*reorder=*/false);
        append_warnings(set.report.warnings, ordered.warnings);
        set.report.dropped_frames += ordered.dropped_frames;
        stitched = stitch_sequence(normalized, masks, ordered.order, options);
    }
    append_warnings(set.report.warnings, stitched.warnings);
    set.report.stitch_assembly_json = stitch_assembly_json;
    append_stitched_pages(stitched, source_map, "frame_", options, set);
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no pages produced from video frames");
    }
    set.report.output_pages = static_cast<int>(set.pages.size());
    return set;
}

}  // namespace aiaomr::purify::detail
