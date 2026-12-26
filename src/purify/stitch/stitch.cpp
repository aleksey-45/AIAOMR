#include "overlap.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

#include "../mask/overlay.hpp"

namespace aiaomr::purify::detail {
StitchOutput stitch_sequence(std::span<const common::Image> images,
                             std::span<const Mask> masks, std::span<const int> order,
                             const PurifyOptions& options) {
    StitchOutput out;
    if (images.empty() || order.empty()) {
        return out;
    }
    const double min_overlap = effective_min_overlap(options.min_overlap);
    const int max_side = effective_page_max_side(options);
    // 防止异常输入把拼接页撑到内存上限（M1 无流式拼接）。
    const int max_stitch_height = max_side * 4;

    const std::size_t first = static_cast<std::size_t>(order[0]);
    if (first >= images.size()) {
        return out;
    }
    common::Image page = images[first];
    Mask page_mask = first < masks.size() ? masks[first] : make_mask(page.width, page.height);
    std::vector<int> page_indices{order[0]};
    std::vector<int> seams;

    const auto flush = [&]() {
        if (page.empty()) {
            return;
        }
        StitchedPage stitched;
        stitched.image = page;
        stitched.mask = page_mask;
        stitched.seams = seams;
        stitched.sources = page_indices;
        out.pages.push_back(std::move(stitched));
        page = common::Image{};
        page_mask = Mask{};
        page_indices.clear();
        seams.clear();
    };

    for (std::size_t position = 1; position < order.size(); ++position) {
        const std::size_t index = static_cast<std::size_t>(order[position]);
        if (index >= images.size()) {
            continue;
        }
        common::Image frame = images[index];
        Mask frame_mask =
            index < masks.size() ? masks[index] : make_mask(frame.width, frame.height);
        if (frame.width != page.width) {
            const int new_height = std::max(
                1, static_cast<int>(std::lround(static_cast<double>(frame.height) *
                                                static_cast<double>(page.width) /
                                                static_cast<double>(frame.width))));
            frame = resize_rgb(frame, page.width, new_height);
            frame_mask = resize_mask(frame_mask, frame.width, frame.height);
        }
        const GrayImage gray_page = to_gray(page);
        const GrayImage gray_frame = to_gray(frame);
        const OverlapMatch match =
            match_vertical(gray_page, gray_frame, min_overlap, 0.40, true);
        const int short_side = std::min(page.height, frame.height);
        const int min_rows =
            std::max(4, static_cast<int>(std::lround(min_overlap * short_side)));
        const bool overlap_ok = match.rows >= min_rows && match.score >= kMinStitchScore;
        const bool weak_overlap_ok =
            options.stitch_gaps && match.rows >= min_rows && match.score >= 0.60;
        if (!overlap_ok && !weak_overlap_ok) {
            PurifyWarning warning;
            warning.code = options.stitch_gaps ? "stitched_without_overlap" : "low_overlap";
            warning.message =
                options.stitch_gaps
                    ? "no reliable overlap; appended in input order (rows=" +
                          std::to_string(match.rows) + ", score=" +
                          std::to_string(match.score) + ")"
                    : "overlap too small or unreliable; kept separate pages (rows=" +
                          std::to_string(match.rows) + ", score=" +
                          std::to_string(match.score) + ")";
            warning.where = common::Rect{0, std::max(0, page.height - 1), page.width, 1};
            out.warnings.push_back(std::move(warning));
            if (!options.stitch_gaps) {
                flush();
                page = std::move(frame);
                page_mask = std::move(frame_mask);
                page_indices = {order[position]};
                continue;
            }
            // V 显式开启：按输入顺序直接接上，中间留白缝；保留 seam 证据。
            const int gap_px = std::max(4, static_cast<int>(std::lround(frame.height * 0.005)));
            common::Image merged;
            merged.width = page.width;
            merged.height = page.height + gap_px + frame.height;
            merged.channels = page.channels;
            merged.pixels.assign(merged.byte_size(), 255);
            for (int y = 0; y < page.height; ++y) {
                std::copy(page.row(y), page.row(y) + page.stride(), merged.row(y));
            }
            for (int y = 0; y < frame.height; ++y) {
                std::copy(frame.row(y), frame.row(y) + frame.stride(),
                          merged.row(page.height + gap_px + y));
            }
            Mask merged_mask = make_mask(merged.width, merged.height);
            if (!page_mask.empty() && page_mask.width == merged.width) {
                for (int y = 0; y < page.height && y < page_mask.height; ++y) {
                    std::copy(page_mask.bits.data() + page_mask.index(0, y),
                              page_mask.bits.data() + page_mask.index(0, y) + merged.width,
                              merged_mask.bits.data() + merged_mask.index(0, y));
                }
            }
            if (!frame_mask.empty() && frame_mask.width == merged.width) {
                for (int y = 0; y < frame.height && y < frame_mask.height; ++y) {
                    std::copy(frame_mask.bits.data() + frame_mask.index(0, y),
                              frame_mask.bits.data() + frame_mask.index(0, y) + merged.width,
                              merged_mask.bits.data() +
                                  merged_mask.index(0, page.height + gap_px + y));
                }
            }
            seams.push_back(page.height);
            page = std::move(merged);
            page_mask = std::move(merged_mask);
            page_indices.push_back(order[position]);
            continue;
        }
        const int overlap_rows = match.rows;
        const int band_start = page.height - overlap_rows;
        if (page.height + frame.height - overlap_rows > max_stitch_height) {
            PurifyWarning warning;
            warning.code = "stitch_height_limit";
            warning.message = "stitched page would exceed memory guard; split into pages";
            warning.where = std::nullopt;
            out.warnings.push_back(std::move(warning));
            flush();
            page = std::move(frame);
            page_mask = std::move(frame_mask);
            page_indices = {order[position]};
            continue;
        }
        // 接缝取重叠带内的行投影谷底：两侧墨迹都不多的行。
        const int page_threshold = std::max(1, otsu_threshold(gray_page));
        const int frame_threshold = std::max(1, otsu_threshold(gray_frame));
        const InkCounts page_ink =
            count_ink(gray_page, page_threshold,
                      common::Rect{0, band_start, page.width, overlap_rows});
        const InkCounts frame_ink =
            count_ink(gray_frame, frame_threshold, common::Rect{0, 0, frame.width, overlap_rows});
        int seam_offset = 0;
        long best_cost = std::numeric_limits<long>::max();
        const int middle = overlap_rows / 2;
        for (int offset = 0; offset < overlap_rows; ++offset) {
            const long cost = std::max(
                static_cast<long>(page_ink.rows[static_cast<std::size_t>(offset)]),
                static_cast<long>(frame_ink.rows[static_cast<std::size_t>(offset)]));
            if (cost < best_cost ||
                (cost == best_cost && std::abs(offset - middle) < std::abs(seam_offset - middle))) {
                best_cost = cost;
                seam_offset = offset;
            }
        }
        const int gap_threshold = std::max(4, page.width / 500);
        if (best_cost > gap_threshold) {
            // 带内没有空白行：最低墨行常是谱表间缝里仍穿过谱号/符干尾的行（V 拼接实测：切在
            // treble 谱号下缘 → 谱号读不出、target clef unknown）。改切重叠带中点——落在
            // 谱线带内时两侧帧的谱线连续，接缝不可见（同帧内容，不丢字形）。
            seam_offset = middle;
            PurifyWarning warning;
            warning.code = "seam_no_gap";
            warning.message = "no blank row in overlap band; seam uses overlap band middle";
            warning.where = common::Rect{0, band_start + seam_offset, page.width, 1};
            out.warnings.push_back(std::move(warning));
        }
        const int cut = band_start + seam_offset;
        const int new_height = cut + (frame.height - seam_offset);
        common::Image merged;
        merged.width = page.width;
        merged.height = new_height;
        merged.channels = page.channels;
        merged.pixels.resize(static_cast<std::size_t>(new_height) * merged.stride());
        const auto page_cut_bytes = static_cast<std::ptrdiff_t>(cut) *
                                    static_cast<std::ptrdiff_t>(page.stride());
        std::copy(page.pixels.begin(), page.pixels.begin() + page_cut_bytes,
                  merged.pixels.begin());
        const int bottom_rows = frame.height - seam_offset;
        std::copy(frame.pixels.begin() +
                      static_cast<std::ptrdiff_t>(seam_offset) *
                          static_cast<std::ptrdiff_t>(frame.stride()),
                  frame.pixels.end(),
                  merged.pixels.begin() + static_cast<std::ptrdiff_t>(cut) *
                                              static_cast<std::ptrdiff_t>(merged.stride()));
        Mask merged_mask = make_mask(page.width, new_height);
        if (!page_mask.empty() && page_mask.width == page.width) {
            for (int y = 0; y < cut && y < page_mask.height; ++y) {
                std::copy(page_mask.bits.data() + page_mask.index(0, y),
                          page_mask.bits.data() + page_mask.index(0, y) + page.width,
                          merged_mask.bits.data() + merged_mask.index(0, y));
            }
        }
        if (!frame_mask.empty() && frame_mask.width == page.width) {
            for (int y = 0; y < bottom_rows && y < frame_mask.height; ++y) {
                std::copy(frame_mask.bits.data() + frame_mask.index(0, seam_offset + y),
                          frame_mask.bits.data() + frame_mask.index(0, seam_offset + y) +
                              page.width,
                          merged_mask.bits.data() + merged_mask.index(0, cut + y));
            }
        }
        page = std::move(merged);
        page_mask = std::move(merged_mask);
        seams.push_back(cut);
        page_indices.push_back(order[position]);
    }
    flush();
    return out;
}

}  // namespace aiaomr::purify::detail
