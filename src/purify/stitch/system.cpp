#include "system.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "../mask/overlay.hpp"

namespace aiaomr::purify::detail {
namespace {

constexpr double kDarkThreshold = 170.0;
constexpr double kLinePixelFraction = 0.35;
constexpr double kBandGapFraction = 0.095;
constexpr int kBandSampleWidth = 160;
constexpr double kMinBandScore = 0.45;
constexpr int kMaxOverlapBands = 3;
constexpr int kBandGapPx = 12;
// 完整度得分的饱和值：五线谱 5 线、低音 TAB 4 弦即视为“完整”，
// 多出来的线（5/6 弦 TAB、UI 横线）不再加分，避免把带 UI 线的帧选进来。
constexpr int kCompleteStaffLines = 5;
constexpr int kCompleteTabStrings = 4;

double band_ncc(const GrayImage& upper, const GrayImage& lower) {
    if (upper.empty() || lower.empty()) {
        return -1.0;
    }
    const GrayImage a = resize_gray_to_width(upper, kBandSampleWidth);
    const GrayImage b = resize_gray_to_width(lower, kBandSampleWidth);
    if (a.empty() || b.empty()) {
        return -1.0;
    }
    const int rows = std::min(a.height, b.height);
    if (rows < 2) {
        return -1.0;
    }
    double sum_a = 0.0;
    double sum_b = 0.0;
    double sq_a = 0.0;
    double sq_b = 0.0;
    double cross = 0.0;
    const int cols = std::min(a.width, b.width);
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            const double va = static_cast<double>(a.at(x, y));
            const double vb = static_cast<double>(b.at(x, y));
            sum_a += va;
            sum_b += vb;
            sq_a += va * va;
            sq_b += vb * vb;
            cross += va * vb;
        }
    }
    const double n = static_cast<double>(rows) * static_cast<double>(cols);
    const double mean_a = sum_a / n;
    const double mean_b = sum_b / n;
    const double var_a = std::max(0.0, sq_a / n - mean_a * mean_a);
    const double var_b = std::max(0.0, sq_b / n - mean_b * mean_b);
    if (var_a < 1e-6 || var_b < 1e-6) {
        return -1.0;
    }
    return (cross / n - mean_a * mean_b) / std::sqrt(var_a * var_b);
}

struct FrameBands {
    std::vector<SystemBand> bands;
    std::vector<GrayImage> samples;   // 每个 band 的灰度缩略（匹配用）
    bool ok{false};
};

FrameBands extract_bands(const common::Image& image) {
    FrameBands result;
    const GrayImage gray = to_gray(image);
    result.bands = detect_system_bands(gray);
    if (result.bands.size() < 2) {
        return result;
    }
    result.samples.reserve(result.bands.size());
    for (const SystemBand& band : result.bands) {
        // 匹配用核心 + 少量上下白边（印刷号/符干）；输出仍用完整 band。
        const int match_margin_top =
            std::max(12, static_cast<int>(std::lround(gray.height * 0.025)));
        const int match_margin_bottom =
            std::max(8, static_cast<int>(std::lround(gray.height * 0.02)));
        const int sample_y0 = std::max(
            band.y0, (band.core_y1 > band.core_y0 ? band.core_y0 : band.y0) - match_margin_top);
        const int sample_y1 = std::min(
            band.y1, (band.core_y1 > band.core_y0 ? band.core_y1 : band.y1) + match_margin_bottom);
        const int height = sample_y1 - sample_y0;
        if (height <= 2) {
            return FrameBands{};
        }
        GrayImage sample;
        sample.width = gray.width;
        sample.height = height;
        sample.pixels.resize(static_cast<std::size_t>(gray.width) *
                             static_cast<std::size_t>(height));
        for (int y = 0; y < height; ++y) {
            const uint8_t* source = gray.pixels.data() + gray.index(0, sample_y0 + y);
            std::copy(source, source + gray.width,
                      sample.pixels.data() + sample.index(0, y));
        }
        result.samples.push_back(std::move(sample));
    }

    result.ok = true;
    return result;
}

// 取相邻帧的重叠系统带数：后帧前 k 个系统带与前帧最后 k 个一一对应。
int overlap_band_count(const FrameBands& upper, const FrameBands& lower) {
    const int limit = std::min({kMaxOverlapBands, static_cast<int>(upper.samples.size()),
                                static_cast<int>(lower.samples.size())});
    int best_k = 0;
    double best_score = -2.0;
    for (int k = 1; k <= limit; ++k) {
        double sum = 0.0;
        bool valid = true;
        for (int t = 0; t < k; ++t) {
            const double score = band_ncc(upper.samples[upper.samples.size() - k + t],
                                          lower.samples[static_cast<std::size_t>(t)]);
            if (score < 0.0) {
                valid = false;
                break;
            }
            sum += score;
        }
        if (!valid) {
            continue;
        }
        const double average = sum / static_cast<double>(k);
        if (average > best_score) {
            best_score = average;
            best_k = k;
        }
    }
    return best_score >= kMinBandScore ? best_k : 0;
}

common::Image crop_band_image(const common::Image& image, const SystemBand& band,
                              int page_width) {
    common::Image out;
    out.width = page_width;
    out.height = band.y1 - band.y0;
    out.channels = 3;
    out.pixels.assign(out.byte_size(), 255);
    if (out.width <= 0 || out.height <= 0) {
        return common::Image{};
    }
    const int copy_width = std::min({page_width, image.width});
    for (int y = 0; y < out.height; ++y) {
        const uint8_t* source = image.row(band.y0 + y);
        std::copy(source, source + static_cast<std::size_t>(copy_width) * image.channels,
                  out.row(y));
    }
    return out;
}

Mask crop_band_mask(const Mask& mask, const SystemBand& band, int page_width) {
    Mask out = make_mask(page_width, band.y1 - band.y0);
    if (mask.empty() || mask.width != page_width) {
        return out;
    }
    const int copy_width = std::min(page_width, mask.width);
    for (int y = 0; y < out.height; ++y) {
        if (band.y0 + y >= mask.height) {
            break;
        }
        std::copy(mask.bits.data() + mask.index(0, band.y0 + y),
                  mask.bits.data() + mask.index(0, band.y0 + y) + copy_width,
                  out.bits.data() + out.index(0, y));
    }
    return out;
}

// 重叠系统带的完整度：五线块 + TAB 块的行数按饱和值计分。
// 视频帧底/顶被 UI 或画面裁掉时，同一系统在相邻帧里一残一全；旧实现总保留
// 先出现（上一帧）的版本，导致残缺 TAB 带（只剩 2 根弦）进入拼接页，
// 下游 M3 读不到被裁掉的弦。这里只在“下一帧版本确实更完整”时替换，
// 完整度相同则保持原顺序（不改变既有 V 拼接行为）。
int band_completeness_score(const SystemBand& band) {
    return std::min(band.staff_lines, kCompleteStaffLines) +
           std::min(band.tab_lines, kCompleteTabStrings);
}

bool lower_band_preferred(const SystemBand& upper, const SystemBand& lower) {
    const int upper_score = band_completeness_score(upper);
    const int lower_score = band_completeness_score(lower);
    if (upper_score != lower_score) {
        return lower_score > upper_score;
    }
    // 线数相同：带上下白边墨迹更多的一版更完整（另一帧可能把符梁/高音符截断）。
    const long upper_ink = upper.top_ink + upper.bottom_ink;
    const long lower_ink = lower.top_ink + lower.bottom_ink;
    return lower_ink > upper_ink + 30;
}

}  // namespace

std::vector<SystemBand> detect_system_bands(const GrayImage& gray) {
    if (gray.empty()) {
        return {};
    }
    std::vector<int> row_line_pixels(static_cast<std::size_t>(gray.height), 0);
    for (int y = 0; y < gray.height; ++y) {
        int line_pixels = 0;
        for (int x = 0; x < gray.width; ++x) {
            if (static_cast<double>(gray.at(x, y)) < kDarkThreshold) {
                ++line_pixels;
            }
        }
        row_line_pixels[static_cast<std::size_t>(y)] = line_pixels;
    }
    const int min_pixels =
        std::max(8, static_cast<int>(std::lround(gray.width * kLinePixelFraction)));
    std::vector<int> line_rows;
    for (int y = 0; y < gray.height; ++y) {
        if (row_line_pixels[static_cast<std::size_t>(y)] >= min_pixels) {
            line_rows.push_back(y);
        }
    }

    if (line_rows.size() < 4) {
        return {};
    }

    std::vector<int> centers;
    int cluster_begin = line_rows.front();
    int cluster_end = line_rows.front();
    for (std::size_t index = 1; index < line_rows.size(); ++index) {
        const int y = line_rows[index];
        if (y - cluster_end <= 3) {
            cluster_end = y;
        } else {
            centers.push_back((cluster_begin + cluster_end) / 2);
            cluster_begin = y;
            cluster_end = y;
        }
    }
    centers.push_back((cluster_begin + cluster_end) / 2);

    const int top_margin =
        std::max(12, static_cast<int>(std::lround(gray.height * 0.025)));
    const int bottom_margin =
        std::max(8, static_cast<int>(std::lround(gray.height * 0.02)));
    const int block_gap =
        std::max(30, static_cast<int>(std::lround(gray.height * 0.04)));
    const int pair_gap =
        std::max(60, static_cast<int>(std::lround(gray.height * 0.12)));

    // 先把“行中心”聚成线块：同一组五线/TAB 内行距约 17–25px；跨过谱号空隙就断开。
    struct Block {
        int begin{0};
        int end{0};
        int lines{0};
    };
    std::vector<Block> blocks;
    Block current{centers.front(), centers.front(), 1};
    for (std::size_t index = 1; index < centers.size(); ++index) {
        const int y = centers[index];
        if (y - current.end <= block_gap) {
            current.end = y;
            ++current.lines;
        } else {
            blocks.push_back(current);
            current = Block{y, y, 1};
        }
    }
    blocks.push_back(current);
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(),
                                [](const Block& block) { return block.lines < 2; }),
                 blocks.end());
    if (blocks.empty()) {
        return {};
    }

    // 系统 = 五线块 + TAB 块（两块相邻、间隙在谱表/TAB 的正常范围内）。
    std::vector<SystemBand> bands;
    for (std::size_t index = 0; index < blocks.size();) {
        std::size_t end_index = index;
        if (index + 1 < blocks.size()) {
            const int gap = blocks[index + 1].begin - blocks[index].end;
            if (gap >= 0 && gap <= pair_gap) {
                end_index = index + 1;
            }
        }
        SystemBand band;
        band.y0 = std::max(0, blocks[index].begin - top_margin);
        band.y1 = std::min(gray.height, blocks[end_index].end + bottom_margin);
        band.staff_lines = blocks[index].lines;
        band.tab_lines = end_index == index ? 0 : blocks[end_index].lines;
        // 统计带上下白边里的墨迹：同一系统在两帧里可能一个完整、一个被截断，
        // 完整版本的墨迹更多，拼接时优先选完整版本（完整覆盖截断）。
        const int height = band.y1 - band.y0;
        const int top_strip = std::max(8, height / 4);
        const int bottom_strip = std::max(8, height / 8);
        for (int y = band.y0; y < std::min(band.y1, band.y0 + top_strip); ++y) {
            for (int x = 0; x < gray.width; ++x) {
                band.top_ink += gray.at(x, y) < kDarkThreshold ? 1 : 0;
            }
        }
        for (int y = std::max(band.y0, band.y1 - bottom_strip); y < band.y1; ++y) {
            for (int x = 0; x < gray.width; ++x) {
                band.bottom_ink += gray.at(x, y) < kDarkThreshold ? 1 : 0;
            }
        }
        if (band.y1 - band.y0 >= 20) {
            bands.push_back(band);
        }
        index = end_index + 1;
    }
    // 过滤顶部/底部被 UI 或残线切出来的“半系统”。
    if (bands.size() >= 3) {
        std::vector<int> heights;
        heights.reserve(bands.size());
        for (const SystemBand& band : bands) {
            heights.push_back(band.y1 - band.y0);
        }
        std::sort(heights.begin(), heights.end());
        const int median = heights[heights.size() / 2];
        const int min_height = std::max(50, static_cast<int>(median * 0.45));
        bands.erase(std::remove_if(bands.begin(), bands.end(),
                                   [min_height](const SystemBand& band) {
                                       return band.y1 - band.y0 < min_height;
                                   }),
                    bands.end());
    }
    return bands;
}

StitchOutput stitch_systems(std::span<const common::Image> images,
                            std::span<const Mask> masks, const PurifyOptions& options) {
    StitchOutput out;
    if (images.empty()) {
        return out;
    }
    std::vector<FrameBands> frames;
    frames.reserve(images.size());
    for (std::size_t index = 0; index < images.size(); ++index) {
        FrameBands bands = extract_bands(images[index]);
        if (!bands.ok) {
            PurifyWarning warning;
            warning.code = "system_stitch_failed";
            warning.message =
                "video frame " + std::to_string(index) + " has no usable system bands";
            out.warnings.push_back(std::move(warning));
            out.pages.clear();
            return out;
        }
        frames.push_back(std::move(bands));
    }

    int page_width = images.front().width;
    for (const common::Image& image : images) {
        page_width = std::min(page_width, image.width);
    }
    if (page_width < 2) {
        return out;
    }
    const int max_side = effective_max_side(options.max_side_px);
    // 系统带拼接按整页高度切页：优先保留原分辨率，避免一页过高被 finalize 缩到很小。
    const int max_stitch_height = max_side;

    StitchedPage page;
    page.image.width = page_width;
    page.image.height = 0;
    page.image.channels = 3;
    page.mask = make_mask(page_width, 1);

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

    const auto append_band = [&](const FrameBands& frame, std::size_t band_index,
                                 int source) {
        const SystemBand& band = frame.bands[band_index];
        const common::Image& source_image = images[static_cast<std::size_t>(source)];
        const int source_height = source_image.height;
        // 输出时给系统带留足白边：检测带本身很窄，这里额外扩上 6%/下 5% 页高；
        // 只在同一帧内与相邻 band 的边界夹住，避免重叠；首/尾带直接用页面边界。
        const int extra_top =
            std::max(24, static_cast<int>(std::lround(source_height * 0.06)));
        const int extra_bottom =
            std::max(18, static_cast<int>(std::lround(source_height * 0.05)));
        int out_y0 = std::max(0, band.y0 - extra_top);
        int out_y1 = std::min(source_height, band.y1 + extra_bottom);
        if (band_index > 0) {
            out_y0 = std::max(out_y0, frame.bands[band_index - 1].y1);
        }
        if (band_index + 1 < frame.bands.size()) {
            out_y1 = std::min(out_y1, frame.bands[band_index + 1].y0);
        }
        if (out_y1 <= out_y0) {
            out_y0 = band.y0;
            out_y1 = band.y1;
        }
        SystemBand output_band;
        output_band.y0 = out_y0;
        output_band.y1 = out_y1;
        const int band_height = output_band.y1 - output_band.y0;
        if (band_height <= 0) {
            return;
        }
        if (page.image.height > 0 &&
            page.image.height + kBandGapPx + band_height > max_stitch_height) {
            flush_page();
        }
        const bool first_on_page = page.image.height == 0;
        const bool frame_boundary =
            !page.sources.empty() && page.sources.back() != source;
        const int gap = first_on_page ? 0 : kBandGapPx;
        if (frame_boundary) {
            page.seams.push_back(page.image.height);
        }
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
        const common::Image band_image = crop_band_image(images[static_cast<std::size_t>(
                                                             source)], output_band, page_width);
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
        const Mask band_mask =
            static_cast<std::size_t>(source) < masks.size()
                ? crop_band_mask(masks[static_cast<std::size_t>(source)], output_band, page_width)
                : make_mask(page_width, band_height);
        for (int y = 0; y < band_height && y < band_mask.height; ++y) {
            std::copy(band_mask.bits.data() + band_mask.index(0, y),
                      band_mask.bits.data() + band_mask.index(0, y) + page_width,
                      merged_mask.bits.data() +
                          merged_mask.index(0, old_height + gap + y));
        }
        page.image = std::move(merged);
        page.mask = std::move(merged_mask);
        if (page.sources.empty() || page.sources.back() != source) {
            page.sources.push_back(source);
        }
    };

    // 先把所有帧的系统带排成一条输出序列，再做重叠去重与选帧。
    // 必须延迟输出：重叠带的完整版本可能在下一帧，要等两帧都检测完才能选；
    // 序列里的条目在下一帧出现同内容版本且更完整时会被替换（内容只保留一份）。
    struct BandRef {
        std::size_t frame{0};
        std::size_t band{0};
    };
    std::vector<BandRef> sequence;
    const auto append_frame_bands = [&sequence, &frames](std::size_t frame,
                                                         std::size_t first_band) {
        for (std::size_t band_index = first_band; band_index < frames[frame].bands.size();
             ++band_index) {
            sequence.push_back(BandRef{frame, band_index});
        }
    };

    append_frame_bands(0, 0);
    for (std::size_t frame_index = 1; frame_index < frames.size(); ++frame_index) {
        const int overlap = overlap_band_count(frames[frame_index - 1], frames[frame_index]);
        if (overlap == 0) {
            PurifyWarning warning;
            warning.code = "stitched_without_overlap";
            warning.message = "system bands: no overlap between frame " +
                              std::to_string(frame_index - 1) + " and " +
                              std::to_string(frame_index) + "; concatenated in input order";
            warning.where = std::nullopt;
            out.warnings.push_back(std::move(warning));
        }
        const std::size_t overlap_count = static_cast<std::size_t>(overlap);
        const std::size_t previous_bands = frames[frame_index - 1].bands.size();
        for (std::size_t pair = 0; pair < overlap_count; ++pair) {
            const std::size_t upper_band = previous_bands - overlap_count + pair;
            for (auto ref = sequence.rbegin(); ref != sequence.rend(); ++ref) {
                if (ref->frame != frame_index - 1 || ref->band != upper_band) {
                    continue;
                }
                if (lower_band_preferred(frames[frame_index - 1].bands[upper_band],
                                         frames[frame_index].bands[pair])) {
                    ref->frame = frame_index;
                    ref->band = pair;
                }
                break;
            }
        }
        append_frame_bands(frame_index, overlap_count);
    }
    for (const BandRef& ref : sequence) {
        append_band(frames[ref.frame], ref.band, static_cast<int>(ref.frame));
    }
    flush_page();
    if (out.pages.empty()) {
        PurifyWarning warning;
        warning.code = "system_stitch_failed";
        warning.message = "system stitching produced no page";
        out.warnings.push_back(std::move(warning));
    }
    return out;
}

}  // namespace aiaomr::purify::detail
