#include "internal.hpp"

#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../deskew/estimate.hpp"
#include "../deskew/rotate.hpp"
#include "../stitch/order.hpp"
#include "../stitch/overlap.hpp"
#include "../stitch/system.hpp"
#include "../warnings.hpp"

namespace aiaomr::purify::detail {
namespace {

// V 系统带拼接首轮失败后的去斜回退：倾斜页的行投影被打断（±2° 时单行暗像素占比掉到
// 0.6×页宽以下），系统带检测拿不到线行，整帧回退又没有 systems。这里按帧用与 P 几何回退
// 同一组多阈值估角，取首个 |angle| <= max_deskew_deg 的候选把帧与 mask 转正；没有任何帧
// 可转（无可靠候选/全部超上限/关闭去斜）时返回 nullopt，调用方保留原整帧回退。正常可拼接
// 输入首轮就有页，不进入这里，输出与基线逐字节一致。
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

VideoStitchResult stitch_video_frames(std::span<const common::Image> images,
                                      std::span<const Mask> masks, const PurifyOptions& options,
                                      const PurifyOptions& stitch_options,
                                      std::vector<PurifyWarning>& warnings) {
    VideoStitchResult result;
    if (options.system_stitch) {
        result.output = stitch_systems(images, masks, stitch_options);
        // 倾斜 V 帧：系统带检测失败且启用去斜时，逐帧估角→转正→重试同一系统带拼接。
        // 仅在首轮无页时触发；救回成功才替换结果并记专用 warning，失败/无候选/关闭去斜
        // 保持原整帧回退路径与其警告。
        if (result.output.pages.empty() && options.enable_deskew) {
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
