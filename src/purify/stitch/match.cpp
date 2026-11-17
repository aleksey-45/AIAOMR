#include "overlap.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>


namespace aiaomr::purify::detail {
namespace {

// 粗搜索在 ~384px 宽的缩略图上做；细化在全分辨率上。
constexpr int kSampleWidth = 384;
constexpr double kBlankVariance = 4.0;     // 灰度方差 < 4 视为“空白带”
constexpr double kFlatVariance = 1e-6;
constexpr int kMaxRefineRows = 3;          // 细化半径 = 3 个缩略图像素

double ncc_strip(const GrayImage& upper, int upper_row, const GrayImage& lower, int lower_row,
                 int width, int rows) {
    if (rows <= 0 || width <= 0) {
        return -1.0;
    }
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(rows);
    double sum_a = 0.0;
    double sum_b = 0.0;
    double sum_aa = 0.0;
    double sum_bb = 0.0;
    double sum_ab = 0.0;
    for (int r = 0; r < rows; ++r) {
        const uint8_t* a = upper.pixels.data() + upper.index(0, upper_row + r);
        const uint8_t* b = lower.pixels.data() + lower.index(0, lower_row + r);
        for (int x = 0; x < width; ++x) {
            const double va = a[x];
            const double vb = b[x];
            sum_a += va;
            sum_b += vb;
            sum_aa += va * va;
            sum_bb += vb * vb;
            sum_ab += va * vb;
        }
    }
    const double inv = 1.0 / static_cast<double>(count);
    const double mean_a = sum_a * inv;
    const double mean_b = sum_b * inv;
    const double variance_a = std::max(0.0, sum_aa * inv - mean_a * mean_a);
    const double variance_b = std::max(0.0, sum_bb * inv - mean_b * mean_b);
    if (variance_a < kBlankVariance && variance_b < kBlankVariance) {
        // 两边都是空白/纯色带：这只是“无从比较”，不是匹配证据；给低于拼接阈值的分数，
        // 宁可输出多页 + low_overlap，也不把无关帧强行拼上。
        return 0.40 - std::fabs(mean_a - mean_b) / 255.0 * 0.10;
    }
    if (variance_a < kFlatVariance || variance_b < kFlatVariance) {
        return -1.0;
    }
    const double covariance = sum_ab * inv - mean_a * mean_b;
    const double ncc = covariance / std::sqrt(variance_a * variance_b);
    return std::clamp(ncc, -1.0, 1.0);
}

}  // namespace

double region_ncc(const GrayImage& upper, int upper_row, const GrayImage& lower, int lower_row,
                  int width, int rows) {
    return ncc_strip(upper, upper_row, lower, lower_row, width, rows);
}

OverlapMatch match_vertical(const GrayImage& upper, const GrayImage& lower, double min_overlap,
                            double max_overlap, bool refine) {
    OverlapMatch best;
    if (upper.empty() || lower.empty()) {
        return best;
    }
    const int width = std::min(upper.width, lower.width);
    if (width < 2) {
        return best;
    }
    const int sample_width = std::min(kSampleWidth, width);
    const GrayImage upper_small = resize_gray_to_width(upper, sample_width);
    const GrayImage lower_small = resize_gray_to_width(lower, sample_width);
    const int short_side = std::min(upper_small.height, lower_small.height);
    const int min_rows = std::max(
        4, static_cast<int>(std::lround(min_overlap * static_cast<double>(short_side))));
    const int max_rows = std::min(
        {(upper_small.height - 1), (lower_small.height - 1),
         static_cast<int>(std::lround(max_overlap * static_cast<double>(lower_small.height)))});
    if (max_rows < min_rows) {
        return best;
    }
    double best_score = -2.0;
    int best_rows = 0;
    for (int rows = min_rows; rows <= max_rows; ++rows) {
        const double score = ncc_strip(upper_small, upper_small.height - rows, lower_small, 0,
                                       sample_width, rows);
        if (score > best_score) {
            best_score = score;
            best_rows = rows;
        }
    }
    if (best_rows <= 0) {
        return best;
    }
    const double coarse_scale =
        static_cast<double>(lower.height) / static_cast<double>(lower_small.height);
    if (!refine) {
        best.rows = std::max(1, static_cast<int>(std::lround(best_rows * coarse_scale)));
        best.score = std::max(0.0, best_score);
        return best;
    }
    const double scale_upper =
        static_cast<double>(upper.height) / static_cast<double>(upper_small.height);
    const double scale_lower =
        static_cast<double>(lower.height) / static_cast<double>(lower_small.height);
    const double scale = std::max(scale_upper, scale_lower);
    const int center = static_cast<int>(std::lround(best_rows * scale_lower));
    const int refine_margin = std::max(2, static_cast<int>(std::ceil(kMaxRefineRows * scale)));
    const int min_full = std::max(
        4, static_cast<int>(std::lround(min_overlap * static_cast<double>(
                                std::min(upper.height, lower.height)))));
    const int max_full = std::min(
        {(upper.height - 1), (lower.height - 1),
         static_cast<int>(std::lround(max_overlap * static_cast<double>(lower.height)))});
    double full_best = -2.0;
    int full_rows = 0;
    for (int rows = std::max(min_full, center - refine_margin);
         rows <= std::min(max_full, center + refine_margin); ++rows) {
        const double score = ncc_strip(upper, upper.height - rows, lower, 0, width, rows);
        if (score > full_best) {
            full_best = score;
            full_rows = rows;
        }
    }
    if (full_rows <= 0) {
        best.rows = std::max(1, static_cast<int>(std::lround(best_rows * coarse_scale)));
        best.score = std::max(0.0, best_score);
        return best;
    }
    best.rows = full_rows;
    best.score = std::max(0.0, full_best);
    return best;
}

double frame_similarity(const GrayImage& upper, const GrayImage& lower) {
    if (upper.empty() || lower.empty()) {
        return 0.0;
    }
    const int width = std::min({upper.width, lower.width, kSampleWidth});
    if (width < 2) {
        return 0.0;
    }
    const GrayImage a = resize_gray_to_width(upper, width);
    const GrayImage b = resize_gray_to_width(lower, width);
    const int rows = std::min(a.height, b.height);
    if (rows <= 0) {
        return 0.0;
    }
    double difference = 0.0;
    std::size_t count = 0;
    for (int y = 0; y < rows; ++y) {
        const uint8_t* pa = a.pixels.data() + a.index(0, y);
        const uint8_t* pb = b.pixels.data() + b.index(0, y);
        for (int x = 0; x < width; ++x) {
            difference += std::fabs(static_cast<double>(pa[x]) - static_cast<double>(pb[x]));
            ++count;
        }
    }
    const double mean_error = difference / static_cast<double>(count);
    return std::max(0.0, 1.0 - mean_error / 255.0);
}

}  // namespace aiaomr::purify::detail
