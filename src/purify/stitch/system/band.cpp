#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../internal/image_ops.hpp"
#include "../../mask/overlay.hpp"
#include "../cut_plan.hpp"
#include "../system.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {

// 当前页有内容时落到 out.pages，并重置 page；页宽/通道用 page_width 恢复。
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

// 一条系统带裁好后的像素、与拼接后高度一致的 Mask 和最终高度。
struct ComposedBand {
    common::Image image;
    Mask mask;
    int height{0};
};

// 系统带留白，按 staff 线距写死，不跟页高走；上方保底 3.5 个线距。
// 印刷小节号在五线上方约 1-2 个线距；五线外的加线高音/超高符梁可能更高。带间空间足够时
// 上边界跟到上一条系统 TAB 末行与本条五线的中点，避免固定 3.5 线距把高音/加线裁掉；
// 再往上就是上一条系统的残行/播放器，不属于本系统。
// 下方 1.5 个线距：TAB 末弦数字、下滑音/力度记号都长在 TAB 下面。
// 0.5 个线距是最低安全边（任何一侧都不许切进墨迹）。
constexpr double kBandPadTopSpacings = 3.5;
constexpr double kBandPadBottomSpacings = 1.5;
constexpr double kBandPadMinSpacings = 0.5;
// 页内系统间空白（相对 staff 线距）的下限：约 4 个线距，保证“系统之间”明显宽于“系统内
// staff→TAB”，否则后阶段按间隙分带会把两条系统并成一条。
constexpr double kPageBandGapSpacings = 4.0;

// 五线最上线 / TAB 最下线的行号；线中心缺失（残带）时返回 nullopt。
std::optional<int> content_top(const SystemBand& band) {
    if (band.first_line_centers.empty()) {
        return std::nullopt;
    }
    return band.first_line_centers.front();
}

std::optional<int> content_bottom(const SystemBand& band) {
    if (band.second_line_centers.empty()) {
        return std::nullopt;
    }
    return band.second_line_centers.back();
}

} // namespace

// 一条完整系统的裁剪行区间：内容（五线最上线 .. TAB 末弦）+ 固定留白，再与同帧相邻系统
// 在中点处分界。带外的东西（帧顶/帧底被切剩的残谱、播放器灰带、系统间空白）不属于任何
// 系统，按分界直接丢掉。
bool resolve_band_crop(const BandRef& ref, const FrameBands& frame, const common::Image& source,
                       SystemBand* crop_band) {
    if (source.height <= 0 || ref.band >= frame.bands.size()) {
        return false;
    }
    const int source_height = source.height;
    const SystemBand& band = frame.bands[ref.band];
    const double spacing = band_line_spacing(band);
    const std::optional<int> top_line = content_top(band);
    const std::optional<int> bottom_line = content_bottom(band);
    if (!top_line || !bottom_line || !(spacing > 1.0) || *bottom_line <= *top_line) {
        return false;
    }
    const int min_pad = std::max(2, static_cast<int>(std::lround(spacing * kBandPadMinSpacings)));
    const int rule_bottom = static_cast<int>(std::lround(spacing * kBandPadBottomSpacings));
    const int rule_top = *top_line - static_cast<int>(std::lround(spacing * kBandPadTopSpacings));
    int top = rule_top;
    int bottom =
        std::max(band.y1 + band_extra_bottom(source_height, spacing), *bottom_line + rule_bottom);
    // 与同帧相邻系统在中点处分界：上一条的 TAB 尾行、下一条的小节号都不越界进来。
    if (ref.band > 0) {
        if (const std::optional<int> previous_bottom = content_bottom(frame.bands[ref.band - 1])) {
            // 上一条系统 TAB 末行与本条五线之间是本条高音/加线的活动区；按中点分界，
            // 取更高的边界，避免固定 3.5 线距把超高音/加线裁掉。
            top = std::min(top, (*previous_bottom + *top_line) / 2);
        }
    }
    if (ref.band + 1 < frame.bands.size()) {
        if (const std::optional<int> next_top = content_top(frame.bands[ref.band + 1])) {
            bottom = std::min(bottom, (*bottom_line + *next_top) / 2);
        }
    }
    // 不许切到墨迹：至少留 min_pad。
    top = std::min(top, *top_line - min_pad);
    bottom = std::max(bottom, *bottom_line + min_pad);
    if (ref.prepend_frame >= 0) {
        // 小节号行由上一帧补回：本帧顶部那几行是被切一半的字，只留 min_pad 白边。
        top = *top_line - min_pad;
    }
    if (ref.clamp_y1 >= 0) {
        // 跨帧合并：上帧末带只到 clamp_y1，别把下条系统的小节号一起带走。
        bottom = std::min(bottom, ref.clamp_y1);
    }
    top = std::clamp(top, 0, source_height - 1);
    bottom = std::clamp(bottom, top + 1, source_height);
    // 合并时本帧从 skip 行开始取（上面几行用上帧缺失带替换），否则用正常起点。
    crop_band->y0 = ref.merging() ? std::max(0, ref.merge_skip) : top;
    crop_band->y1 = bottom;
    return crop_band->y1 - crop_band->y0 > 0;
}

// 页内系统带之间留多少空白：裁剪把带内上方的比例白边换成了规则留白（可能跟着高音墨迹走更
// 远），少掉的那段挪到带间，页内系统节距和改动前一致（下游按页高估节距处不受影响）；再给
// 一个按线距的下限，保证“系统之间”明显大于“系统内 staff→TAB”，否则按间隙分带会并掉一条。
int page_band_gap(const OrderedStitchContext& ctx, const BandRef& ref, int band_height) {
    const SystemBand& band = ctx.frames[ref.frame].bands[ref.band];
    const double spacing = band_line_spacing(band);
    const common::Image& source = ctx.images[static_cast<std::size_t>(ref.frame)];
    int old_top = 0;
    int applied_top = static_cast<int>(std::lround(spacing * kBandPadTopSpacings));
    const std::optional<int> top_line = content_top(band);
    if (top_line) {
        old_top = std::max(0, *top_line - band.y0) + band_extra_top(source.height, spacing);
        SystemBand crop_band;
        if (!ref.merging() && resolve_band_crop(ref, ctx.frames[ref.frame], source, &crop_band)) {
            applied_top = std::max(0, *top_line - crop_band.y0);
        }
    }
    const int min_pitch_gap = static_cast<int>(std::lround(spacing * kPageBandGapSpacings));
    return std::max({band_gap_px(band_height), old_top - applied_top, min_pitch_gap});
}

namespace {

// 裁出带像素；号行补回/P2.5 跨帧合并时把两段拼成一段，Mask 与拼接后高度对齐。
bool compose_band(const OrderedStitchContext& ctx, const BandRef& ref, int source, int band_width,
                  const SystemBand& crop_band, ComposedBand* composed) {
    const common::Image& source_image = ctx.images[static_cast<std::size_t>(source)];
    int band_height = crop_band.y1 - crop_band.y0;
    common::Image band_image = crop_band_image(source_image, crop_band, band_width);
    Mask band_mask;
    if (ctx.options.keep_page_mask) {
        band_mask =
            static_cast<std::size_t>(source) < ctx.masks.size()
                ? crop_band_mask(ctx.masks[static_cast<std::size_t>(source)], crop_band, band_width)
                : make_mask(band_width, band_height);
    }
    // 小节号行被帧顶切掉时，用上一帧同一系统带的号行补在上面。
    const bool has_prepend = ref.prepend_frame >= 0 && ref.prepend_y1 > ref.prepend_y0 &&
                             static_cast<std::size_t>(ref.prepend_frame) < ctx.images.size();
    bool has_merged_mask = false;
    Mask merged_band_mask;
    if (has_prepend) {
        SystemBand strip_band;
        strip_band.y0 = ref.prepend_y0;
        strip_band.y1 = ref.prepend_y1;
        const common::Image strip = crop_band_image(
            ctx.images[static_cast<std::size_t>(ref.prepend_frame)], strip_band, band_width);
        common::Image combined;
        combined.width = band_width;
        combined.height = strip.height + band_image.height;
        combined.channels = 3;
        combined.pixels.assign(combined.byte_size(), 255);
        for (int y = 0; y < strip.height; ++y) {
            std::copy(strip.row(y), strip.row(y) + band_width * 3, combined.row(y));
        }
        for (int y = 0; y < band_image.height; ++y) {
            std::copy(band_image.row(y), band_image.row(y) + band_width * 3,
                      combined.row(strip.height + y));
        }
        band_image = std::move(combined);
        band_height = band_image.height;
    } else if (ref.merging() && static_cast<std::size_t>(ref.merge_frame) < ctx.images.size()) {
        // P2.5：上帧缺失带（号行 + 系统上部线块）+ 下帧首带下半部分 = 一条完整系统。
        SystemBand prefix_band;
        prefix_band.y0 = ref.merge_prefix_y0;
        prefix_band.y1 = ref.merge_prefix_y1;
        const int prefix_height = prefix_band.y1 - prefix_band.y0;
        if (prefix_height <= 0) {
            return false;
        }
        const common::Image prefix = crop_band_image(
            ctx.images[static_cast<std::size_t>(ref.merge_frame)], prefix_band, band_width);
        Mask prefix_mask;
        if (ctx.options.keep_page_mask) {
            prefix_mask = static_cast<std::size_t>(ref.merge_frame) < ctx.masks.size()
                              ? crop_band_mask(ctx.masks[static_cast<std::size_t>(ref.merge_frame)],
                                               prefix_band, band_width)
                              : make_mask(band_width, prefix_height);
        }
        common::Image combined;
        combined.width = band_width;
        combined.height = prefix_height + band_image.height;
        combined.channels = 3;
        combined.pixels.assign(combined.byte_size(), 255);
        for (int y = 0; y < prefix.height; ++y) {
            std::copy(prefix.row(y), prefix.row(y) + band_width * 3, combined.row(y));
        }
        for (int y = 0; y < band_image.height; ++y) {
            std::copy(band_image.row(y), band_image.row(y) + band_width * 3,
                      combined.row(prefix_height + y));
        }
        band_image = std::move(combined);
        band_height = band_image.height;
        if (ctx.options.keep_page_mask) {
            merged_band_mask = make_mask(band_width, band_height);
            for (int y = 0; y < prefix_mask.height && y < band_height; ++y) {
                std::copy(prefix_mask.bits.data() + prefix_mask.index(0, y),
                          prefix_mask.bits.data() + prefix_mask.index(0, y) + band_width,
                          merged_band_mask.bits.data() + merged_band_mask.index(0, y));
            }
            for (int y = 0; y < band_mask.height && prefix_height + y < band_height; ++y) {
                std::copy(band_mask.bits.data() + band_mask.index(0, y),
                          band_mask.bits.data() + band_mask.index(0, y) + band_width,
                          merged_band_mask.bits.data() +
                              merged_band_mask.index(0, prefix_height + y));
            }
            has_merged_mask = true;
        }
    }
    composed->image = std::move(band_image);
    composed->height = band_height;
    composed->mask = has_merged_mask ? std::move(merged_band_mask) : std::move(band_mask);
    return true;
}

// 把一条裁好的带贴到当前页（必要时先按页边界/页高 flush），并记录页来源与 P2.5 合并证据。
// page_source 是页归属帧（BandRef::page_group），band 像素来源在 ref.frame，两者可能不同：
// 内容版本来自后续帧时，页边界仍按首次出现的位置切。
void place_band_on_page(OrderedStitchContext& ctx, const BandRef& ref, int band_width,
                        ComposedBand composed, bool allow_page_break, int page_source) {
    const int band_height = composed.height;
    // ordered_sequence + preserve_input_pages：页分组变化即页边界（页序=输入页序），
    // 同一分组内仍按 max_stitch_height 切页；flush 后下一分组的行不会补回上一页。
    const bool source_frame_boundary =
        !ctx.page.sources.empty() && ctx.page.sources.back() != page_source;
    if (allow_page_break) {
        if (ctx.options.preserve_input_pages &&
            ctx.options.stitch_domain == StitchDomain::kOrderedSequence &&
            ctx.page.image.height > 0 && source_frame_boundary) {
            flush_stitch_page(ctx);
        }
        const int band_gap = page_band_gap(ctx, ref, band_height);
        if (ctx.page.image.height > 0 &&
            ctx.page.image.height + band_gap + band_height > ctx.max_stitch_height) {
            flush_stitch_page(ctx);
        }
    }
    const bool first_on_page = ctx.page.image.height == 0;
    if (first_on_page) {
        ctx.page.image.width = band_width;
        if (ctx.options.keep_page_mask) {
            ctx.page.mask = make_mask(band_width, 0);
        }
    }
    const bool frame_boundary = !ctx.page.sources.empty() && ctx.page.sources.back() != page_source;
    const int gap = first_on_page ? 0 : page_band_gap(ctx, ref, band_height);
    if (frame_boundary) {
        ctx.page.seams.push_back(ctx.page.image.height);
    }
    const int old_height = ctx.page.image.height;
    const int new_height = old_height + gap + band_height;
    if (old_height == 0 || ctx.page.image.width == band_width) {
        // 页图只往末尾追加：省掉每条带重新分配并拷贝整页的二次成本。
        ctx.page.image.width = band_width;
        ctx.page.image.channels = 3;
        ctx.page.image.pixels.resize(
            static_cast<std::size_t>(new_height) * static_cast<std::size_t>(band_width) * 3, 255);
        ctx.page.image.height = new_height;
        for (int y = 0; y < band_height; ++y) {
            std::copy(composed.image.row(y), composed.image.row(y) + band_width * 3,
                      ctx.page.image.row(old_height + gap + y));
        }
    } else {
        common::Image merged;
        merged.width = band_width;
        merged.height = new_height;
        merged.channels = 3;
        merged.pixels.assign(merged.byte_size(), 255);
        for (int y = 0; y < old_height; ++y) {
            std::copy(ctx.page.image.row(y), ctx.page.image.row(y) + band_width * 3, merged.row(y));
        }
        for (int y = 0; y < band_height; ++y) {
            std::copy(composed.image.row(y), composed.image.row(y) + band_width * 3,
                      merged.row(old_height + gap + y));
        }
        ctx.page.image = std::move(merged);
    }
    if (ctx.options.keep_page_mask) {
        if (ctx.page.mask.width == band_width) {
            // 与页图一样只往末尾追加：resize 保留旧行并零填新增行（含 gap/mask 缺口），
            // 省掉每带重建整页 mask 的 O(页高²) 拷贝与双份瞬时缓冲。
            ctx.page.mask.bits.resize(
                static_cast<std::size_t>(new_height) * static_cast<std::size_t>(band_width), 0);
            ctx.page.mask.height = new_height;
            for (int y = 0; y < band_height && y < composed.mask.height; ++y) {
                std::copy(composed.mask.bits.data() + composed.mask.index(0, y),
                          composed.mask.bits.data() + composed.mask.index(0, y) + band_width,
                          ctx.page.mask.bits.data() +
                              static_cast<std::size_t>(old_height + gap + y) * band_width);
            }
        } else {
            Mask merged_mask = make_mask(band_width, new_height);
            for (int y = 0; y < old_height && y < ctx.page.mask.height; ++y) {
                std::copy(ctx.page.mask.bits.data() + ctx.page.mask.index(0, y),
                          ctx.page.mask.bits.data() + ctx.page.mask.index(0, y) + band_width,
                          merged_mask.bits.data() + merged_mask.index(0, y));
            }
            for (int y = 0; y < band_height && y < composed.mask.height; ++y) {
                std::copy(composed.mask.bits.data() + composed.mask.index(0, y),
                          composed.mask.bits.data() + composed.mask.index(0, y) + band_width,
                          merged_mask.bits.data() + merged_mask.index(0, old_height + gap + y));
            }
            ctx.page.mask = std::move(merged_mask);
        }
    }
    if (ctx.page.sources.empty() || ctx.page.sources.back() != page_source) {
        ctx.page.sources.push_back(page_source);
    }
    // P2.5 provenance：只记合并出来的带，band 用最终落位后的页坐标。
    if (ref.merging()) {
        SystemOrigin origin;
        origin.band = common::Rect{0, old_height + gap, ctx.page_width, band_height};
        origin.merged_from = ref.merged_from;
        origin.merge_confidence = ref.merge_confidence;
        ctx.page.system_origins.push_back(std::move(origin));
    }
}

// 输出一条系统带（含上下留白、号行补回、P2.5 跨帧合并）；裁剪高度无效时跳过。
void append_band(OrderedStitchContext& ctx, const BandRef& ref, const FrameBands& frame,
                 bool allow_page_break) {
    const int source = static_cast<int>(ref.frame);
    const common::Image& source_image = ctx.images[static_cast<std::size_t>(source)];
    // ordered_sequence + preserve_input_pages：每页宽度用该输入页自己的宽度（不取全局 min，
    // 避免静默裁窄不同宽输入）；旧滚动路径仍用全局 min 宽保证拼页一致。
    const bool per_page_width = ctx.options.preserve_input_pages &&
                                ctx.options.stitch_domain == StitchDomain::kOrderedSequence;
    const int band_width = per_page_width ? source_image.width : ctx.page_width;
    SystemBand crop_band;
    if (!resolve_band_crop(ref, frame, source_image, &crop_band)) {
        return;
    }
    ComposedBand composed;
    if (!compose_band(ctx, ref, source, band_width, crop_band, &composed)) {
        return;
    }
    place_band_on_page(ctx, ref, band_width, std::move(composed), allow_page_break,
                       static_cast<int>(ref.page_group));
}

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
