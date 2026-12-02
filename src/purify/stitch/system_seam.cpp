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
constexpr double kMinBandScore = 0.45;
// 只重叠 1 条带时，比较的正是帧顶/帧底那条常被切残的带：整带灰度 NCC 在“残片 vs 完整行”上
// 也能到 0.5 左右，曾把 yuai 的 59-63 与 64-68 误判成重复、整行被丢弃。单带重叠必须再用
// 行内容 NCC 佐证（同一条系统内容接近），或整带 NCC 足够高；多条带重叠维持原判据。
constexpr double kMinSingleBandScore = 0.70;
constexpr double kMinSingleContentScore = 0.90;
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
    result.bands = detect_system_bands(gray, SystemDetectParams{});
    if (result.bands.size() < 2) {
        return result;
    }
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
    if (!append_band_samples(gray, result.bands, result)) {
        return FrameBands{};
    }
    result.ok = true;
    return result;
}

int overlap_band_count(const FrameBands& upper, const FrameBands& lower) {
    const int limit = std::min({kMaxOverlapBands, static_cast<int>(upper.samples.size()),
                                static_cast<int>(lower.samples.size())});
    int best_k = 0;
    double best_score = -2.0;
    for (int k = 1; k <= limit; ++k) {
        double sum = 0.0;
        bool valid = true;
        for (int t = 0; t < k; ++t) {
            const double score =
                band_sample_ncc(upper.samples[upper.samples.size() - static_cast<std::size_t>(k) +
                                              static_cast<std::size_t>(t)],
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
        if (k == 1 && average < kMinSingleBandScore) {
            const std::size_t upper_index = upper.samples.size() - 1;
            const double content =
                row_content_ncc(upper.samples[upper_index], upper.bands[upper_index],
                                lower.samples[0], lower.bands[0]);
            if (content < kMinSingleContentScore) {
                continue;
            }
        }
        if (average > best_score) {
            best_score = average;
            best_k = k;
        }
    }
    return best_score >= kMinBandScore ? best_k : 0;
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
