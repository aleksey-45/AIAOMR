#include "internal.hpp"

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../deskew/estimate.hpp"
#include "../deskew/rotate.hpp"
#include "../internal/input_scale.hpp"
#include "../stitch/order.hpp"
#include "../stitch/overlap.hpp"
#include "../stitch/system.hpp"
#include "../warnings.hpp"

namespace aiaomr::purify::detail {
namespace {

// raw-deskew-before-clean：倾斜 V 帧首轮系统带拼接无页时的首选回退。去斜必须发生在 clean
// 之前：V 帧顶部视频黑条在倾斜帧里是斜的，clean_frame_ui 的 edge_ui_bounds 按整行暗占比
// 裁顶，斜黑条会被按最深一侧整行切掉，切到靠上内容（hanabi m2 的顶行 printed 45/67 顶部）。
// 这里对 clean 前的 raw 帧估角（与 P/旧回退同一组多阈值候选与 max_deskew_deg 上限）→
// 剥触边实心暗块及其封闭孔洞 → 转正（白边）→ 再走正常 clean。只有首轮无页且 enable_deskew
// 才进入；正常无斜输入首轮就有页，输出与基线逐字节一致。
struct RawDeskewAttempt {
    std::vector<common::Image> images; // 已剥伪影并转正的 raw 帧，仍需 clean
    std::string summary;               // 已转正帧的 "frame i=angle deg" 诊断摘要
};

std::optional<RawDeskewAttempt>
deskew_raw_frames_for_stitch(std::span<const common::Image> raw_frames,
                             std::span<const int> source_map, const PurifyOptions& options) {
    const double max_skew_deg = std::fabs(options.max_deskew_deg);
    if (!(max_skew_deg > 0.0)) {
        return std::nullopt; // max_deskew_deg<=0 = 不允许旋转；不进入回退
    }
    std::vector<double> angles(source_map.size(), 0.0);
    bool any_rotated = false;
    for (std::size_t index = 0; index < source_map.size(); ++index) {
        const int raw_index = source_map[index];
        if (raw_index < 0 || static_cast<std::size_t>(raw_index) >= raw_frames.size()) {
            continue;
        }
        const auto candidates = estimate_skew_candidates(raw_frames[raw_index], kSkewSearchDeg,
                                                         kFallbackSkewThresholds);
        if (!candidates) {
            continue; // 估角失败当无候选，不阻断其它帧/旧回退
        }
        for (const double angle : candidates.value()) {
            if (std::fabs(angle) <= max_skew_deg) {
                angles[index] = angle;
                any_rotated = true;
                break;
            }
        }
    }
    if (!any_rotated) {
        return std::nullopt;
    }
    RawDeskewAttempt attempt;
    attempt.images.reserve(source_map.size());
    for (std::size_t index = 0; index < source_map.size(); ++index) {
        const int raw_index = source_map[index];
        if (raw_index < 0 || static_cast<std::size_t>(raw_index) >= raw_frames.size()) {
            return std::nullopt;
        }
        common::Image raw = raw_frames[raw_index];
        const double angle = angles[index];
        if (std::fabs(angle) < 1e-6) {
            attempt.images.push_back(std::move(raw));
            continue;
        }
        // 先把触边实心暗块（斜黑条/外露填边，含内部被围住的浅色标题字形）剥白，再转正；
        // 外露白边由 rotate_to_level_in_place 填白，clean 看到的是斜黑条已消失、内容顶端
        // 完整的帧。
        strip_border_dark_artifacts(raw, nullptr);
        // 原地（不扩边）转正：输入帧就是绕帧中心旋转且不扩边裁出的，等中心反向旋转把内容
        // 还原到原像素栅格；扩边旋转带亚像素平移，会把 3px 小节线打成 2px 核心列，
        // 被骨架的细线过滤当成符干丢掉（末小节/末格丢失）。外露角为白边。
        auto rotated = rotate_to_level_in_place(raw, angle);
        if (!rotated) {
            return std::nullopt;
        }
        common::Image leveled = rotated.take();
        // 黑条剥掉后会留下白行/白边；先按墨迹边界裁掉（复用 ink_bounds，不新增阈值），
        // 让 clean 看到的页顶/页边与基线一致（clean 的 ink margin 不会再引入页顶白行：
        // V 号带局部阈值取带内纸底 p90，页顶白行会把 p90 抬到白、纸面反被当墨而读不出号）。
        if (options.clean_video_ui) {
            const common::Rect ink = ink_bounds(leveled, 0);
            if (!ink.empty() && (ink.width < leveled.width || ink.height < leveled.height)) {
                leveled = crop_image(leveled, ink);
            }
        }
        attempt.images.push_back(std::move(leveled));
        if (!attempt.summary.empty()) {
            attempt.summary += ", ";
        }
        attempt.summary +=
            "frame " + std::to_string(raw_index) + "=" + std::to_string(angle) + "deg";
    }
    return attempt;
}

// owned 路径的 raw 回退输入：只有首轮系统带拼接无页且启用去斜时才按路径重解码原始帧，
// 并重放与 purify 相同的输入尺度预处理，得到与借用路径 raw_frames（有效帧）逐像素相同的
// 帧组。任一路径解码失败则整体放弃 raw 回退（返回空，由已清理帧去斜/整帧回退兜底）。
std::vector<common::Image>
decode_raw_frames_for_fallback(std::span<const std::filesystem::path> raw_paths,
                               const PurifyOptions& options) {
    std::vector<common::Image> frames;
    frames.reserve(raw_paths.size());
    for (const std::filesystem::path& path : raw_paths) {
        auto decoded = common::decode_image(path);
        if (!decoded) {
            return {};
        }
        frames.push_back(decoded.take());
    }
    scale_input_frames_in_place(frames, PurifyClass::kV, options);
    return frames;
}

// V 系统带拼接首轮失败后的去斜回退（第二级，兜底）：倾斜页的行投影被打断（±2° 时单行暗
// 像素占比掉到 0.6×页宽以下），系统带检测拿不到线行，整帧回退又没有 systems。这里按帧用
// 与 P 几何回退同一组多阈值估角，取首个 |angle| <= max_deskew_deg 的候选把帧与 mask 转正。
// raw-deskew-before-clean 无候选/救不回时才走到这里；没有任何帧可转（无可靠候选/全部超上限/
// 关闭去斜）时返回 nullopt，调用方保留原整帧回退。正常可拼接输入首轮就有页，不进入这里。
struct DeskewAttempt {
    std::vector<common::Image> images;
    std::vector<Mask> masks;
    std::string summary; // 已转正帧的 "frame i=angle deg" 诊断摘要
};

std::optional<DeskewAttempt> deskew_frames_for_stitch(std::span<const common::Image> images,
                                                      std::span<const Mask> masks,
                                                      const PurifyOptions& options) {
    const double max_skew_deg = std::fabs(options.max_deskew_deg);
    if (!(max_skew_deg > 0.0)) {
        return std::nullopt; // max_deskew_deg<=0 = 不允许旋转；不进入回退
    }
    std::vector<double> angles(images.size(), 0.0);
    bool any_rotated = false;
    for (std::size_t index = 0; index < images.size(); ++index) {
        const auto candidates =
            estimate_skew_candidates(images[index], kSkewSearchDeg, kFallbackSkewThresholds);
        if (!candidates) {
            continue; // prepare_frames 已校验图像；估角失败当无候选，不阻断原回退
        }
        for (const double angle : candidates.value()) {
            if (std::fabs(angle) <= max_skew_deg) {
                angles[index] = angle;
                any_rotated = true;
                break;
            }
        }
    }
    if (!any_rotated) {
        return std::nullopt;
    }
    DeskewAttempt attempt;
    attempt.images.reserve(images.size());
    attempt.masks.reserve(images.size());
    for (std::size_t index = 0; index < images.size(); ++index) {
        Mask input_mask = index < masks.size() ? masks[index] : Mask{};
        const double angle = angles[index];
        if (std::fabs(angle) < 1e-6) {
            attempt.images.push_back(images[index]);
            attempt.masks.push_back(std::move(input_mask));
            continue;
        }
        // 旋转外露边的深色填边/标题残条/底栏在倾斜帧上躲过内容框的边带判据，转正后会落到
        // 页面左/右缘被小节切分当成内容（尾格/并格）；先在帧坐标剥掉与边界连通的暗区。
        common::Image prepared = images[index];
        const int stripped = strip_border_dark_artifacts(prepared, &input_mask);
        auto rotated = rotate_to_level(prepared, angle);
        if (!rotated) {
            return std::nullopt;
        }
        auto rotated_mask =
            rotate_mask_to_level(input_mask, images[index].width, images[index].height, angle);
        if (!rotated_mask) {
            return std::nullopt;
        }
        attempt.images.push_back(rotated.take());
        attempt.masks.push_back(rotated_mask.take());
        if (!attempt.summary.empty()) {
            attempt.summary += ", ";
        }
        attempt.summary += "frame " + std::to_string(index) + "=" + std::to_string(angle) + "deg";
        if (stripped > 0) {
            attempt.summary += "(stripped " + std::to_string(stripped) + "px)";
        }
    }
    return attempt;
}

} // namespace

PurifyOptions stitch_options_for(const PurifyOptions& options,
                                 const recognition::ImageProfile& profile) {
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
    return stitch_options;
}

VideoStitchResult
stitch_video_frames(const PreparedFrames& prepared, std::span<const common::Image> raw_frames,
                    std::span<const std::filesystem::path> raw_paths, const PurifyOptions& options,
                    const PurifyOptions& stitch_options, std::vector<PurifyWarning>& warnings) {
    const std::span<const common::Image> images = prepared.images;
    const std::span<const Mask> masks = prepared.masks;
    VideoStitchResult result;
    if (options.system_stitch) {
        result.output = stitch_systems(images, masks, stitch_options);
        // 倾斜 V 帧：系统带检测失败且启用去斜时回退。首选 raw-deskew-before-clean（raw 帧
        // 估角→转正→重新 clean→重试）；raw 回退救不回时再走旧的已清理帧去斜回退（剥边带
        // 伪影后转正）。仅在首轮无页时触发；救回成功才替换结果/clean warnings 并记专用
        // warning，失败/无候选/关闭去斜保持原整帧回退路径与其警告。
        bool deskew_rescued = false;
        if (result.output.pages.empty() && options.enable_deskew) {
            // 借用路径直接给 raw_frames（有效帧）；owned 路径的原帧已被消费，仅在此处按
            // raw_paths 惰性重解码（未给路径/解码失败则不进入 raw 回退）。
            std::vector<common::Image> owned_raw;
            if (raw_frames.empty() && !raw_paths.empty()) {
                owned_raw = decode_raw_frames_for_fallback(raw_paths, options);
            }
            const std::span<const common::Image> fallback_raw =
                raw_frames.empty() ? std::span<const common::Image>(owned_raw) : raw_frames;
            std::optional<RawDeskewAttempt> raw_attempt =
                deskew_raw_frames_for_stitch(fallback_raw, prepared.source_map, options);
            if (raw_attempt.has_value()) {
                // 转正后的 raw 帧重跑与正常路径相同的 clean；成功时用这次 clean 的 warnings
                // 替换首轮（已丢弃的原始帧）clean warnings，保持“warning 对应实际输出帧”。
                std::vector<PurifyWarning> retry_warnings;
                const std::size_t raw_count = raw_attempt->images.size();
                PreparedFrames retry =
                    prepare_frames_owned(raw_attempt->images, options, retry_warnings);
                if (retry.images.size() == raw_count) {
                    StitchOutput retried =
                        stitch_systems(retry.images, retry.masks, stitch_options);
                    if (!retried.pages.empty()) {
                        warnings = std::move(retry_warnings);
                        PurifyWarning warning;
                        warning.code = "system_stitch_deskew_fallback";
                        warning.message =
                            "system-band stitch failed on skewed frames; deskewed raw frames "
                            "before cleaning (" +
                            raw_attempt->summary + ") and retried";
                        warnings.push_back(std::move(warning));
                        result.output = std::move(retried);
                        deskew_rescued = true;
                    }
                }
            }
            if (!deskew_rescued) {
                const std::optional<DeskewAttempt> attempt =
                    deskew_frames_for_stitch(images, masks, options);
                if (attempt.has_value()) {
                    StitchOutput retried =
                        stitch_systems(attempt->images, attempt->masks, stitch_options);
                    if (!retried.pages.empty()) {
                        PurifyWarning warning;
                        warning.code = "system_stitch_deskew_fallback";
                        warning.message = "system-band stitch failed on skewed frames; deskewed (" +
                                          attempt->summary + ") and retried";
                        retried.warnings.insert(retried.warnings.begin(), std::move(warning));
                        result.output = std::move(retried);
                    }
                }
            }
        }
        result.assembly_json = result.output.assembly_json;
        // 系统带拼接里“没有进任何页”的输入帧 = 内容被相邻帧完全覆盖的冗余帧（preserve 模式
        // 下页按行首次出现分组，冗余帧不产页）。与整帧路径的 dropped_frames 同义，
        // assessment 页语义门据此区分“冗余帧”和“静默丢帧”。
        if (!result.output.pages.empty()) {
            std::vector<char> used(images.size(), 0);
            for (const StitchedPage& page : result.output.pages) {
                for (const int source : page.sources) {
                    if (source >= 0 && static_cast<std::size_t>(source) < used.size()) {
                        used[static_cast<std::size_t>(source)] = 1;
                    }
                }
            }
            for (const char flag : used) {
                if (flag == 0) {
                    ++result.dropped_frames;
                }
            }
        }
        if (result.output.pages.empty()) {
            add_warning(warnings, "system_stitch_fallback",
                        "system-band stitching failed; falling back to full-frame stitching",
                        std::nullopt);
            std::vector<int> identity(images.size());
            for (std::size_t index = 0; index < identity.size(); ++index) {
                identity[index] = static_cast<int>(index);
            }
            result.output = stitch_sequence(images, masks, identity, options);
            result.assembly_json.clear();
        }
    } else {
        // 整帧路径：帧序由调用方给定（V 的捕获顺序 = 自上而下），只做相邻去重、不重排。
        // 重排是启发式，在周期谱面上会给出“看起来更好”的错误顺序，宁可不做。
        FrameOrderResult ordered = order_and_dedupe(images, options, /*reorder=*/false);
        append_warnings(warnings, ordered.warnings);
        result.dropped_frames = ordered.dropped_frames;
        result.output = stitch_sequence(images, masks, ordered.order, options);
    }
    append_warnings(warnings, result.output.warnings);
    return result;
}

} // namespace aiaomr::purify::detail
