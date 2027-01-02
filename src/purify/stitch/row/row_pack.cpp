#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "../../mask/overlay.hpp"
#include "row_assembler.hpp"

namespace aiaomr::purify::detail {

// 4) 打包成页：行间留 kBandGapPx，页高受 page_max_side_px 限制。
void pack_rows_to_pages(const std::vector<RowCandidate>& rows, std::span<const FrameBands> frames,
                        std::span<const common::Image> images, std::span<const Mask> masks,
                        int page_width, int max_stitch_height, const RowPackStats& stats,
                        StitchOutput& out, int* row_count) {
    StitchedPage page;
    page.image.width = page_width;
    page.image.channels = 3;
    const auto flush_page = [&]() {
        if (page.image.height <= 0) {
            return;
        }
        if (page.mask.height != page.image.height) {
            page.mask = make_mask(page_width, page.image.height);
        }
        out.pages.push_back(std::move(page));
        page = StitchedPage{};
        page.image.width = page_width;
        page.image.channels = 3;
    };
    const auto append_band_image = [&](const common::Image& band_image, const Mask& band_mask,
                                       int source_frame, int secondary_source_frame,
                                       const std::vector<MergePart>& merged_from,
                                       double confidence) {
        const int band_height = band_image.height;
        if (band_height <= 0) {
            return;
        }
        const int band_gap = band_gap_px(band_height);
        if (page.image.height > 0 &&
            page.image.height + band_gap + band_height > max_stitch_height) {
            flush_page();
        }
        const bool first_on_page = page.image.height == 0;
        const int gap = first_on_page ? 0 : band_gap;
        const int old_height = page.image.height;
        const int new_height = old_height + gap + band_height;
        common::Image merged;
        merged.width = page_width;
        merged.height = new_height;
        merged.channels = 3;
        merged.pixels.assign(merged.byte_size(), 255);
        for (int y = 0; y < old_height; ++y) {
            std::copy(page.image.row(y), page.image.row(y) + page_width * 3, merged.row(y));
        }
        for (int y = 0; y < band_height; ++y) {
            std::copy(band_image.row(y), band_image.row(y) + page_width * 3,
                      merged.row(old_height + gap + y));
        }
        Mask merged_mask = make_mask(page_width, new_height);
        for (int y = 0; y < old_height && y < page.mask.height; ++y) {
            std::copy(page.mask.bits.data() + page.mask.index(0, y),
                      page.mask.bits.data() + page.mask.index(0, y) + page_width,
                      merged_mask.bits.data() + merged_mask.index(0, y));
        }
        for (int y = 0; y < band_height && y < band_mask.height; ++y) {
            std::copy(band_mask.bits.data() + band_mask.index(0, y),
                      band_mask.bits.data() + band_mask.index(0, y) + page_width,
                      merged_mask.bits.data() + merged_mask.index(0, old_height + gap + y));
        }
        page.image = std::move(merged);
        page.mask = std::move(merged_mask);
        if (page.sources.empty() || page.sources.back() != source_frame) {
            page.sources.push_back(source_frame);
        }
        if (secondary_source_frame >= 0 && secondary_source_frame != source_frame &&
            (page.sources.empty() || page.sources.back() != secondary_source_frame)) {
            page.sources.push_back(secondary_source_frame);
        }
        if (!merged_from.empty()) {
            SystemOrigin origin;
            origin.band = common::Rect{0, old_height + gap, page_width, band_height};
            origin.merged_from = merged_from;
            origin.merge_confidence = confidence;
            page.system_origins.push_back(std::move(origin));
        }
    };

    for (const RowCandidate& row : rows) {
        if (!row.merged) {
            const FrameBands& frame = frames[row.frame];
            const SystemBand& band = frame.bands[row.band];
            const common::Image& source_image = images[row.frame];
            const int source_height = source_image.height;
            const int extra_top = band_extra_top(source_height, band_line_spacing(band));
            const int extra_bottom = band_extra_bottom(source_height, band_line_spacing(band));
            int out_y0 = std::max(0, band.y0 - extra_top);
            int out_y1 = std::min(source_height, band.y1 + extra_bottom);
            if (row.band > 0) {
                out_y0 = std::max(out_y0, frame.bands[row.band - 1].y1);
            }
            if (row.band + 1 < frame.bands.size()) {
                out_y1 = std::min(out_y1, frame.bands[row.band + 1].y0);
            }
            if (out_y1 <= out_y0) {
                out_y0 = band.y0;
                out_y1 = band.y1;
            }
            SystemBand crop_band;
            crop_band.y0 = out_y0;
            crop_band.y1 = out_y1;
            common::Image band_image = crop_band_image(source_image, crop_band, page_width);
            Mask band_mask = row.frame < masks.size()
                                 ? crop_band_mask(masks[row.frame], crop_band, page_width)
                                 : make_mask(page_width, band_image.height);
            append_band_image(band_image, band_mask, static_cast<int>(row.frame), -1, {}, 1.0);
            continue;
        }
        // 合并行：上帧 [upper_y0, 上帧高) + 下帧 [0, lower_end)，两帧之间可能留白。
        const common::Image& upper_image = images[row.frame];
        const common::Image& lower_image = images[row.lower_frame];
        const int merged_height = row.meta.y1;
        common::Image band_image;
        band_image.width = page_width;
        band_image.height = merged_height;
        band_image.channels = 3;
        band_image.pixels.assign(band_image.byte_size(), 255);
        const Mask empty_mask;
        const Mask& upper_mask = row.frame < masks.size() ? masks[row.frame] : empty_mask;
        const Mask& lower_mask =
            row.lower_frame < masks.size() ? masks[row.lower_frame] : empty_mask;
        Mask band_mask = make_mask(page_width, merged_height);
        for (int offset = 0; offset < merged_height; ++offset) {
            const int coordinate = row.upper_y0 + offset;
            const common::Image* source_image = nullptr;
            const Mask* source_mask = nullptr;
            int source_row = 0;
            if (coordinate >= 0 && coordinate < upper_image.height) {
                source_image = &upper_image;
                source_mask = &upper_mask;
                source_row = coordinate;
            } else {
                const int lower_row = coordinate - row.lower_shift;
                if (lower_row >= 0 && lower_row < lower_image.height) {
                    source_image = &lower_image;
                    source_mask = &lower_mask;
                    source_row = lower_row;
                }
            }
            if (source_image == nullptr) {
                continue;
            }
            const int copy_width = std::min(page_width, source_image->width);
            std::copy(source_image->row(source_row),
                      source_image->row(source_row) +
                          static_cast<std::size_t>(copy_width) * source_image->channels,
                      band_image.row(offset));
            if (!source_mask->empty() && source_mask->width == page_width &&
                source_row < source_mask->height) {
                std::copy(source_mask->bits.data() + source_mask->index(0, source_row),
                          source_mask->bits.data() + source_mask->index(0, source_row) + copy_width,
                          band_mask.bits.data() + band_mask.index(0, offset));
            }
        }
        append_band_image(band_image, band_mask, static_cast<int>(row.frame),
                          static_cast<int>(row.lower_frame), row.merged_from, row.confidence);
    }
    flush_page();
    if (row_count != nullptr) {
        *row_count = static_cast<int>(stats.rows);
    }
    PurifyWarning summary;
    summary.code = "row_mode_packed";
    summary.message = "row mode: " + std::to_string(images.size()) + " frames -> " +
                      std::to_string(stats.complete_rows) + " complete rows + " +
                      std::to_string(stats.merged_rows) + " merged partial rows + " +
                      std::to_string(stats.covered) + " covered partials (" +
                      std::to_string(stats.partial_total) + " partials, " +
                      std::to_string(stats.unmerged) + " unmerged, " +
                      std::to_string(stats.candidates - stats.rows) + " duplicates) -> " +
                      std::to_string(stats.rows) + " unique rows on " +
                      std::to_string(out.pages.size()) + " page(s);";
    summary.where = std::nullopt;
    out.warnings.push_back(std::move(summary));
    if (out.pages.empty()) {
        PurifyWarning warning;
        warning.code = "system_stitch_failed";
        warning.message = "row mode: system stitching produced no page";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
    }
}
} // namespace aiaomr::purify::detail
