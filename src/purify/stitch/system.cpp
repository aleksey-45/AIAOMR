#include "system.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "../internal/page_ops.hpp"
#include "../mask/overlay.hpp"
#include "system_internal.hpp"
#include "system/internal.hpp"
#include "system_rows.hpp"

namespace aiaomr::purify::detail {
namespace {

// 检测每帧的系统带；任一帧失败即告警并让调用方回退（旧路径行为）。
bool extract_all_bands(OrderedStitchContext& ctx) {
    ctx.frames.reserve(ctx.images.size());
    for (std::size_t index = 0; index < ctx.images.size(); ++index) {
        FrameBands bands = extract_bands(ctx.images[index]);
        if (!bands.ok) {
            PurifyWarning warning;
            warning.code = "system_stitch_failed";
            warning.message =
                "video frame " + std::to_string(index) + " has no usable system bands";
            ctx.out.warnings.push_back(std::move(warning));
            ctx.out.pages.clear();
            return false;
        }
        ctx.frames.push_back(std::move(bands));
    }
    return true;
}

// 拼页宽度取所有输入帧的最小宽；preserve 页序时单带仍用源帧自己的宽（见 append_band）。
int stitch_page_width(std::span<const common::Image> images) {
    int page_width = images.front().width;
    for (const common::Image& image : images) {
        page_width = std::min(page_width, image.width);
    }
    return page_width;
}

} // namespace

StitchOutput stitch_systems_ordered(std::span<const common::Image> images,
                                    std::span<const Mask> masks, const PurifyOptions& options,
                                    int* row_count) {
    StitchOutput out;
    if (images.empty()) {
        return out;
    }
    OrderedStitchContext ctx{images, masks, options};
    if (!extract_all_bands(ctx)) {
        return ctx.out;
    }
    ctx.page_width = stitch_page_width(images);
    if (ctx.page_width < 2) {
        return ctx.out;
    }
    // 系统带拼接按整页高度切页：优先保留原分辨率，避免一页过高被 finalize 缩到很小。
    ctx.max_stitch_height = effective_page_max_side(options);
    ctx.page.image.width = ctx.page_width;
    ctx.page.image.height = 0;
    ctx.page.image.channels = 3;
    ctx.page.mask = make_mask(ctx.page_width, 1);

    std::vector<BandRef> deduped_sequence = dedupe_band_sequence(ctx, build_band_sequence(ctx));
    if (row_count != nullptr) {
        *row_count = static_cast<int>(deduped_sequence.size());
    }
    // ---- task-77：preserve 页序按输入帧分组 ----
    // dedupe/merge 可能把后一帧的 band 保留到前一帧 band 之前（kept=ref 替换），序列不再按帧
    // 单调；preserve 下 plan_pages 只按“连续同帧”切页，会导致同一帧的页被后续帧页夹开
    // （stay/yuai page_sources 0,1,2,3,4,3,5,4,5...）。这里按 source frame 稳定分组：
    // 页序=输入帧序，帧内 band 顺序不变；单帧超高仍可多页，但不会穿插其他帧。
    if (options.preserve_input_pages && options.stitch_domain == StitchDomain::kOrderedSequence) {
        std::stable_sort(
            deduped_sequence.begin(), deduped_sequence.end(),
            [](const BandRef& left, const BandRef& right) { return left.frame < right.frame; });
    }
    render_ordered_pages(ctx, deduped_sequence);
    if (ctx.out.pages.empty()) {
        PurifyWarning warning;
        warning.code = "system_stitch_failed";
        warning.message = "system stitching produced no page";
        ctx.out.warnings.push_back(std::move(warning));
    }
    return ctx.out;
}

StitchOutput stitch_systems(std::span<const common::Image> images, std::span<const Mask> masks,
                            const PurifyOptions& options) {
    // 输入域显式声明（M4）：不再按文件名/帧数/顺序检测猜路径。
    if (options.stitch_domain == StitchDomain::kVideoRow) {
        return stitch_systems_rows(images, masks, options);
    }
    // scan / ordered_sequence 都走旧顺序拼接（P/S 与已按捕获顺序的 V 截图）。
    return stitch_systems_ordered(images, masks, options);
}

} // namespace aiaomr::purify::detail
