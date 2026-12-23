#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../mask/overlay.hpp"
#include "../cut_plan.hpp"
#include "../system.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {

void flush_stitch_page(OrderedStitchContext& ctx) {
    if (ctx.page.image.height <= 0) {
        return;
    }
    if (ctx.options.keep_page_mask && (ctx.page.mask.height != ctx.page.image.height ||
                                       ctx.page.mask.width != ctx.page.image.width)) {
        ctx.page.mask = make_mask(ctx.page.image.width, ctx.page.image.height);
    }
    ctx.out.pages.push_back(std::move(ctx.page));
    ctx.page = StitchedPage{};
    ctx.page.image.width = ctx.page_width;
    ctx.page.image.channels = 3;
}

namespace {

// 预估一条带在输出页上的高度（含上下留白/合并/补号行），<=0 表示该带不落页。
int estimate_band_height(const OrderedStitchContext& ctx, const BandRef& ref) {
    const FrameBands& frame = ctx.frames[ref.frame];
    const common::Image& source = ctx.images[static_cast<std::size_t>(ref.frame)];
    SystemBand crop_band;
    if (!resolve_band_crop(ref, frame, source, &crop_band)) {
        return 0;
    }
    int height = crop_band.y1 - crop_band.y0;
    if (height <= 0) {
        return 0;
    }
    const bool has_prepend = ref.prepend_frame >= 0 && ref.prepend_y1 > ref.prepend_y0 &&
                             static_cast<std::size_t>(ref.prepend_frame) < ctx.images.size();
    if (has_prepend) {
        height += ref.prepend_y1 - ref.prepend_y0;
    } else if (ref.merging() && static_cast<std::size_t>(ref.merge_frame) < ctx.images.size()) {
        height += ref.merge_prefix_y1 - ref.merge_prefix_y0;
    }
    return std::max(0, height);
}

// cut-plan 无效时回退：逐带增量打包（由 append_band 自己按页边界/页高 flush）。
void render_incrementally(OrderedStitchContext& ctx, const std::vector<BandRef>& deduped_sequence) {
    for (const BandRef& ref : deduped_sequence) {
        append_band(ctx, ref, ctx.frames[ref.frame], /*allow_page_break=*/true);
    }
    flush_stitch_page(ctx);
}

// cut-plan 有效时按页渲染：页元数据先落到 page，再按 CutPage 的 band 区间逐带贴图。
void render_cut_pages(OrderedStitchContext& ctx, const std::vector<BandRef>& deduped_sequence,
                      const std::vector<std::size_t>& span_band_indices,
                      const std::vector<CutPage>& cut_pages, const CutPolicy& cut_policy) {
    ctx.out.pages.reserve(cut_pages.size());
    for (std::size_t page_index = 0; page_index < cut_pages.size(); ++page_index) {
        const CutPage& cut_page = cut_pages[page_index];
        if (ctx.page.image.height > 0) {
            flush_stitch_page(ctx);
        }
        ctx.page.cut_page_index = static_cast<int>(page_index);
        ctx.page.cut_first_band = static_cast<int>(cut_page.first_band);
        ctx.page.cut_last_band = static_cast<int>(cut_page.last_band);
        ctx.page.cut_preserve_input_pages =
            cut_policy.preserve_input_pages && !cut_policy.legacy_pack_by_height;
        // 预留本页最终高度，避免 append_band 的 vector 倍增扩容在页面增长过程中同时持有
        // 新旧两份页图（峰值内存与拷贝开销）。只影响容量，不改变像素/判定。
        int page_height = 0;
        for (std::size_t slot = cut_page.first_band; slot <= cut_page.last_band; ++slot) {
            const BandRef& ref = deduped_sequence[span_band_indices[slot]];
            const int band_height = estimate_band_height(ctx, ref);
            if (band_height <= 0) {
                continue;
            }
            if (page_height > 0) {
                page_height += page_band_gap(ctx, ref, band_height);
            }
            page_height += band_height;
        }
        if (page_height > 0) {
            ctx.page.image.pixels.reserve(static_cast<std::size_t>(page_height) *
                                          static_cast<std::size_t>(ctx.page_width) * 3);
            if (ctx.options.keep_page_mask) {
                ctx.page.mask.bits.reserve(static_cast<std::size_t>(page_height) *
                                           static_cast<std::size_t>(ctx.page_width));
            }
        }
        for (std::size_t slot = cut_page.first_band; slot <= cut_page.last_band; ++slot) {
            const std::size_t sequence_index = span_band_indices[slot];
            append_band(ctx, deduped_sequence[sequence_index],
                        ctx.frames[deduped_sequence[sequence_index].frame],
                        /*allow_page_break=*/false);
        }
    }
    flush_stitch_page(ctx);
}

} // namespace

// ---- task-75 Phase B：BandSpan → plan_pages → 按 CutPage 逐页 render ----
void render_ordered_pages(OrderedStitchContext& ctx, const std::vector<BandRef>& deduped_sequence) {
    std::vector<BandSpan> spans;
    std::vector<std::size_t> span_band_indices;
    for (std::size_t index = 0; index < deduped_sequence.size(); ++index) {
        const int height = estimate_band_height(ctx, deduped_sequence[index]);
        if (height <= 0) {
            continue;
        }
        BandSpan span;
        // 页归属用首次出现的分组（BandRef::page_group），不是内容版本所在帧：
        // 内容可能被后续帧更完整的副本替换，但行必须留在原来的页里，否则页序乱。
        span.source_frame = deduped_sequence[index].page_group;
        span.y0 = 0;
        span.y1 = height;
        span.height = height;
        spans.push_back(std::move(span));
        span_band_indices.push_back(index);
    }
    CutPolicy cut_policy;
    cut_policy.ordered_pages = ctx.options.stitch_domain == StitchDomain::kOrderedSequence;
    cut_policy.preserve_input_pages = ctx.options.preserve_input_pages;
    cut_policy.max_page_height = ctx.max_stitch_height;
    if (!spans.empty()) {
        // 切页估算必须和贴图用同一个带间空白，否则打包出来的页会超出 max_stitch_height。
        std::vector<int> gaps;
        gaps.reserve(spans.size());
        for (std::size_t slot = 0; slot < spans.size(); ++slot) {
            gaps.push_back(
                page_band_gap(ctx, deduped_sequence[span_band_indices[slot]], spans[slot].height));
        }
        std::sort(gaps.begin(), gaps.end());
        cut_policy.band_gap_px = gaps[gaps.size() / 2];
    }
    cut_policy.legacy_pack_by_height = !ctx.options.preserve_input_pages ||
                                       ctx.options.stitch_domain != StitchDomain::kOrderedSequence;
    std::vector<CutPage> cut_pages = plan_pages(spans, cut_policy);
    if (cut_pages.empty() && !spans.empty()) {
        PurifyWarning warning;
        warning.code = "cut_plan_fallback";
        warning.message = "cut plan invalid (single band > max_page_height or bad span); "
                          "falling back to incremental page flush";
        warning.where = std::nullopt;
        ctx.out.warnings.push_back(std::move(warning));
        render_incrementally(ctx, deduped_sequence);
    } else {
        render_cut_pages(ctx, deduped_sequence, span_band_indices, cut_pages, cut_policy);
    }
}

} // namespace aiaomr::purify::detail
