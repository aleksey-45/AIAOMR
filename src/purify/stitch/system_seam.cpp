#include "system_internal.hpp"
#include "../system/detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "../internal/image_ops.hpp"
#include "../mask/overlay.hpp"

namespace aiaomr::purify::detail {
namespace {

constexpr int kBandSampleWidth = 160;
constexpr int kMaxOverlapBands = 3;
// 完整度得分的饱和值：五线谱 5 线、低音 TAB 4 弦即视为“完整”，
// 多出来的线（5/6 弦 TAB、UI 横线）不再加分，避免把带 UI 线的帧选进来。
constexpr int kCompleteStaffLines = 5;
constexpr int kCompleteTabStrings = 4;

// 重叠系统带的完整度：五线块 + TAB 块的行数按饱和值计分。
// 视频帧底/顶被 UI 或画面裁掉时，同一系统在相邻帧里一残一全；旧实现总保留
// 先出现（上一帧）的版本，导致残缺 TAB 带（只剩 2 根弦）进入拼接页，
// 下游 M3 读不到被裁掉的弦。这里只在“下一帧版本确实更完整”时替换，
// 完整度相同则保持原顺序（不改变既有 V 拼接行为）。
int band_completeness_score(const SystemBand& band) {
    return std::min(band.staff_lines, kCompleteStaffLines) +
           std::min(band.tab_lines, kCompleteTabStrings);
}

// 帧边残带：贴帧上/下边界且缺 staff 线或 TAB 块。完整带即使贴边也不标。
ClipEdge clip_edge_of(const SystemBand& band, int frame_height) {
    const bool touches_bottom = band.y1 >= frame_height - 8;
    const bool touches_top = band.y0 <= row_top_glue_px(band.y1 - band.y0);
    // TAB 块可能只被切掉一半（4 根剩 2 根）：少于完整弦数同样算残带，
    // 否则帧底残带拿不到 kBottom，跨帧去重不会把它和完整副本配成一行。
    const bool incomplete =
        band.tab_lines < kCompleteTabStrings || band.staff_lines < kCompleteStaffLines;
    if (!incomplete) {
        return ClipEdge::kNone;
    }
    if (touches_bottom) {
        return ClipEdge::kBottom;
    }
    if (touches_top) {
        return ClipEdge::kTop;
    }
    return ClipEdge::kNone;
}

void mark_clip_edges(int frame_height, std::vector<SystemBand>* bands) {
    for (SystemBand& band : *bands) {
        band.clip_edge = clip_edge_of(band, frame_height);
    }
}

// 从检测出的带裁匹配缩略图（band 与样本一一对应）。样本高度无效时返回 false。
bool append_band_samples(const GrayImage& gray, const std::vector<SystemBand>& bands,
                         FrameBands& result) {
    result.samples.reserve(bands.size());
    for (const SystemBand& band : bands) {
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
            return false;
        }
        GrayImage sample;
        sample.width = gray.width;
        sample.height = height;
        sample.pixels.resize(static_cast<std::size_t>(gray.width) *
                             static_cast<std::size_t>(height));
        for (int y = 0; y < height; ++y) {
            const uint8_t* source = gray.pixels.data() + gray.index(0, sample_y0 + y);
            std::copy(source, source + gray.width, sample.pixels.data() + sample.index(0, y));
        }
        result.samples.push_back(std::move(sample));
        result.sample_offsets.push_back(sample_y0);
    }
    return true;
}

} // namespace

double band_sample_ncc(const GrayImage& upper, const GrayImage& lower) {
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

FrameBands extract_bands(const common::Image& image) {
    FrameBands result;
    const GrayImage gray = to_gray(image);
    // 视频帧只提交“完整行”：按线距分块判 staff/TAB，只保留同时含 staff 块和 TAB 块的行；
    // 帧顶/帧底的残块（只有 TAB、只有 staff）直接裁掉，后面的拼接/去重只面对完整行。
    std::vector<SystemBand> bands = detect_system_bands_by_spacing(gray, SystemDetectParams{});
    result.bands.reserve(bands.size());
    for (SystemBand& band : bands) {
        if (band.staff_lines < kCompleteStaffLines || band.tab_lines < kCompleteTabStrings) {
            continue;
        }
        result.bands.push_back(std::move(band));
    }
    if (result.bands.empty()) {
        return result;
    }
    mark_clip_edges(gray.height, &result.bands);
    if (!append_band_samples(gray, result.bands, result)) {
        return FrameBands{};
    }
    result.ok = true;
    return result;
}

FrameBands extract_bands_structured(const common::Image& image) {
    FrameBands result;
    const GrayImage gray = to_gray(image);
    result.bands = detect_system_bands_by_spacing(gray, SystemDetectParams{});
    if (result.bands.empty()) {
        return result;
    }
    mark_clip_edges(gray.height, &result.bands);
    if (!append_band_samples(gray, result.bands, result)) {
        return FrameBands{};
    }
    result.ok = true;
    return result;
}

int overlap_band_count(const FrameBands& upper, const FrameBands& lower) {
    const int limit = std::min({kMaxOverlapBands, static_cast<int>(upper.samples.size()),
                                static_cast<int>(lower.samples.size())});
    // 从大重叠往小试：整带灰度 NCC 会被两行共同的谱线/横梁抬到 0.9，曾把
    // “上一帧结尾 + 下一帧开头”的任意两行误判成同一行，替换后整行内容跨帧错位。
    // 改用行级判据（结构 + 内容 + 号行），只接受真正同一条系统。
    for (int k = limit; k >= 1; --k) {
        bool matched = true;
        for (int t = 0; t < k && matched; ++t) {
            const std::size_t upper_index = upper.samples.size() - static_cast<std::size_t>(k - t);
            const std::size_t lower_index = static_cast<std::size_t>(t);
            matched =
                match_row_bands(upper.samples[upper_index], upper.bands[upper_index],
                                upper.sample_offsets.at(upper_index), lower.samples[lower_index],
                                lower.bands[lower_index], lower.sample_offsets.at(lower_index))
                    .matched;
        }
        if (matched) {
            return k;
        }
    }
    return 0;
}

common::Image crop_band_image(const common::Image& image, const SystemBand& band, int page_width) {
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

} // namespace aiaomr::purify::detail
