#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../internal/image_ops.hpp"
#include "../../mask/overlay.hpp"
#include "../system.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {
namespace {

// 一条系统带裁好后的像素、与拼接后高度一致的 Mask 和最终高度。
struct ComposedBand {
    common::Image image;
    Mask mask;
    int height{0};
};

// 计算系统带在源帧里的裁剪行区间：按页高比例留白，并与同帧相邻带/clamp/合并起点夹取。
bool resolve_band_crop(const BandRef& ref, const FrameBands& frame, int source_height,
                       SystemBand* crop_band) {
    const SystemBand& band = frame.bands[ref.band];
    // 输出时给系统带留足白边：检测带本身很窄，这里额外扩上 6%/下 5% 页高；
    // 只在同一帧内与相邻 band 的边界夹住，避免重叠；首/尾带直接用页面边界。
    const int extra_top = band_extra_top(source_height, band_line_spacing(band));
    const int extra_bottom = band_extra_bottom(source_height, band_line_spacing(band));
    int out_y0 = std::max(0, band.y0 - extra_top);
    // 号行从上一帧补回时，本帧顶部那几行是被切掉一半的字（会和补回的号重叠），跳过。
    if (ref.prepend_frame >= 0 && band.first_line > 0) {
        // 半截号行行数固定 6px（TODO task-67：改 staff spacing/线厚比例）。
        out_y0 = std::max(out_y0, band.first_line - 6);
    }
    int out_y1 = std::min(source_height, band.y1 + extra_bottom);
    if (ref.band > 0) {
        out_y0 = std::max(out_y0, frame.bands[ref.band - 1].y1);
    }
    if (ref.band + 1 < frame.bands.size()) {
        out_y1 = std::min(out_y1, frame.bands[ref.band + 1].y0);
    }
    if (ref.clamp_y1 >= 0) {
        out_y1 = std::min(out_y1, ref.clamp_y1);
    }
    if (out_y1 <= out_y0) {
        out_y0 = band.y0;
        out_y1 = band.y1;
    }
    // 合并时本帧从 skip 行开始取（上面几行用上帧缺失带替换），否则用正常扩边起点。
    crop_band->y0 = ref.merging() ? std::max(0, ref.merge_skip) : out_y0;
    crop_band->y1 = out_y1;
    return crop_band->y1 - crop_band->y0 > 0;
}

// 裁出带像素；号行补回/P2.5 跨帧合并时把两段拼成一段，Mask 与拼接后高度对齐。
bool compose_band(const OrderedStitchContext& ctx, const BandRef& ref, int source, int band_width,
                  const SystemBand& crop_band, ComposedBand* composed) {
    const common::Image& source_image = ctx.images[static_cast<std::size_t>(source)];
    int band_height = crop_band.y1 - crop_band.y0;
    common::Image band_image = crop_band_image(source_image, crop_band, band_width);
    Mask band_mask =
        static_cast<std::size_t>(source) < ctx.masks.size()
            ? crop_band_mask(ctx.masks[static_cast<std::size_t>(source)], crop_band, band_width)
            : make_mask(band_width, band_height);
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
        Mask prefix_mask =
            static_cast<std::size_t>(ref.merge_frame) < ctx.masks.size()
                ? crop_band_mask(ctx.masks[static_cast<std::size_t>(ref.merge_frame)], prefix_band,
                                 band_width)
                : make_mask(band_width, prefix_height);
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
        merged_band_mask = make_mask(band_width, band_height);
        for (int y = 0; y < prefix_mask.height && y < band_height; ++y) {
            std::copy(prefix_mask.bits.data() + prefix_mask.index(0, y),
                      prefix_mask.bits.data() + prefix_mask.index(0, y) + band_width,
                      merged_band_mask.bits.data() + merged_band_mask.index(0, y));
        }
        for (int y = 0; y < band_mask.height && prefix_height + y < band_height; ++y) {
            std::copy(band_mask.bits.data() + band_mask.index(0, y),
                      band_mask.bits.data() + band_mask.index(0, y) + band_width,
                      merged_band_mask.bits.data() + merged_band_mask.index(0, prefix_height + y));
        }
        has_merged_mask = true;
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
        const int band_gap = band_gap_px(band_height);
        if (ctx.page.image.height > 0 &&
            ctx.page.image.height + band_gap + band_height > ctx.max_stitch_height) {
            flush_stitch_page(ctx);
        }
    }
    const bool first_on_page = ctx.page.image.height == 0;
    if (first_on_page) {
        ctx.page.image.width = band_width;
        ctx.page.mask = make_mask(band_width, 0);
    }
    const bool frame_boundary = !ctx.page.sources.empty() && ctx.page.sources.back() != page_source;
    const int gap = first_on_page ? 0 : band_gap_px(band_height);
    if (frame_boundary) {
        ctx.page.seams.push_back(ctx.page.image.height);
    }
    const int old_height = ctx.page.image.height;
    const int new_height = old_height + gap + band_height;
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
    ctx.page.image = std::move(merged);
    ctx.page.mask = std::move(merged_mask);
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

} // namespace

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
    if (!resolve_band_crop(ref, frame, source_image.height, &crop_band)) {
        return;
    }
    ComposedBand composed;
    if (!compose_band(ctx, ref, source, band_width, crop_band, &composed)) {
        return;
    }
    place_band_on_page(ctx, ref, band_width, std::move(composed), allow_page_break,
                       static_cast<int>(ref.page_group));
}

} // namespace aiaomr::purify::detail
