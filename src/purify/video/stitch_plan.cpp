#include "internal.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../stitch/order.hpp"
#include "../stitch/overlap.hpp"
#include "../stitch/system.hpp"
#include "../warnings.hpp"

namespace aiaomr::purify::detail {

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
