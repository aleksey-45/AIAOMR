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

constexpr double kDarkThreshold = 170.0;
constexpr double kLinePixelFraction = 0.35;
constexpr double kBandGapFraction = 0.095;
constexpr int kBandSampleWidth = 160;
constexpr double kMinBandScore = 0.45;
constexpr int kMaxOverlapBands = 3;
// 完整度得分的饱和值：五线谱 5 线、低音 TAB 4 弦即视为“完整”，
// 多出来的线（5/6 弦 TAB、UI 横线）不再加分，避免把带 UI 线的帧选进来。
constexpr int kCompleteStaffLines = 5;
constexpr int kCompleteTabStrings = 4;

double band_ncc(const GrayImage& upper, const GrayImage& lower) {
    return band_sample_ncc(upper, lower);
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

// ---- P2.5 跨帧合并的行结构工具（系统带无重叠时用）----
// 行内容检测阈值比谱线阈值宽：视频高亮会把谱线压到 170–210 灰，只认 < 170 会漏线。
constexpr int kContentInkCut = 210;
// 内容块起点扫描：连续这么多行无墨迹就认为进入了系统间空白。
constexpr int kContentBlankRun = 6;
// 线行聚类：同一根线内部允许的行距。
constexpr int kLineClusterGap = 3;

// 行墨迹数（< cut）。
int row_ink_count(const uint8_t* row, int width, int cut) {
    int ink = 0;
    for (int x = 0; x < width; ++x) {
        ink += row[x] < cut ? 1 : 0;
    }
    return ink;
}
}  // namespace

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

namespace {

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
            std::copy(source, source + gray.width,
                      sample.pixels.data() + sample.index(0, y));
        }
        result.samples.push_back(std::move(sample));
    }
    return true;
}

}  // namespace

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

std::vector<int> line_centers(const GrayImage& gray, int y0, int y1) {
    std::vector<int> centers;
    if (gray.empty()) {
        return centers;
    }
    const int begin = std::max(0, y0);
    const int end = std::min(y1, gray.height);
    const int min_pixels =
        std::max(8, static_cast<int>(std::lround(gray.width * kLinePixelFraction)));
    bool in_cluster = false;
    int cluster_begin = 0;
    int cluster_end = 0;
    for (int y = begin; y < end; ++y) {
        const int ink = row_ink_count(gray.pixels.data() + gray.index(0, y), gray.width,
                                      static_cast<int>(kDarkThreshold));
        const bool line_row = ink >= min_pixels;
        if (!line_row) {
            if (in_cluster) {
                centers.push_back((cluster_begin + cluster_end) / 2);
                in_cluster = false;
            }
            continue;
        }
        if (!in_cluster) {
            in_cluster = true;
            cluster_begin = y;
            cluster_end = y;
        } else if (y - cluster_end <= kLineClusterGap) {
            cluster_end = y;
        } else {
            centers.push_back((cluster_begin + cluster_end) / 2);
            cluster_begin = y;
            cluster_end = y;
        }
    }
    if (in_cluster) {
        centers.push_back((cluster_begin + cluster_end) / 2);
    }
    return centers;
}
int find_content_top(const GrayImage& gray, int lo, int hi) {
    if (gray.empty() || hi <= lo) {
        return hi;
    }
    const int start = std::min(hi, gray.height);
    const int bound = std::max(0, lo);
    int top = start;
    int blank_run = 0;
    for (int y = start - 1; y >= bound; --y) {
        const int ink =
            row_ink_count(gray.pixels.data() + gray.index(0, y), gray.width, kContentInkCut);
        if (ink >= 2) {
            blank_run = 0;
            top = y;
        } else if (++blank_run >= kContentBlankRun) {
            break;
        }
    }
    return top;
}

int count_line_rows(const GrayImage& gray, int y0, int y1) {
    if (gray.empty()) {
        return 0;
    }
    const int begin = std::max(0, y0);
    const int end = std::min(y1, gray.height);
    const int min_pixels =
        std::max(8, static_cast<int>(std::lround(gray.width * kLinePixelFraction)));
    int lines = 0;
    for (int y = begin; y < end; ++y) {
        int ink = 0;
        const uint8_t* row = gray.pixels.data() + gray.index(0, y);
        for (int x = 0; x < gray.width; ++x) {
            ink += row[x] < kDarkThreshold ? 1 : 0;
        }
        lines += ink >= min_pixels ? 1 : 0;
    }
    return lines;
}

// ---- 行模式与旧路径重复行去重共用的行级判据 ----
namespace {

// 去重判据里“行结构一致”的容差。
constexpr double kRowDupMaxDegDelta = 1.0;
constexpr double kRowDupMinHeightRatio = 0.85;
constexpr double kRowDupMaxHeightRatio = 1.20;

}  // namespace

GrayImage column_sample(const GrayImage& gray, int max_cols) {
    if (gray.empty() || max_cols <= 0) {
        return GrayImage{};
    }
    const int stride = std::max(1, (gray.width + max_cols - 1) / max_cols);
    GrayImage out;
    out.width = (gray.width + stride - 1) / stride;
    out.height = gray.height;
    out.pixels.resize(static_cast<std::size_t>(out.width) *
                      static_cast<std::size_t>(out.height));
    for (int y = 0; y < out.height; ++y) {
        for (int x = 0; x < out.width; ++x) {
            out.pixels[static_cast<std::size_t>(y) * out.width + x] =
                gray.pixels[gray.index(std::min(gray.width - 1, x * stride), y)];
        }
    }
    return out;
}

// 行内容 NCC：从五线第一根线（first_line）往下对齐，按 24 行一段算 NCC 后取中位数。
// - 从 first_line 对齐（不是带顶）：兼容被帧顶切掉号行的完整行；
// - 去掉“整行都是谱线”的行：staff/TAB 横线在任意两条系统行里几乎相同，直接 NCC 会虚高；
// - 取分段中位数：视频截图带播放器进度条/高亮/浮层文字，少数行被污染时中位数仍稳定。
double row_content_ncc(const GrayImage& upper_sample, const SystemBand& upper_band,
                       const GrayImage& lower_sample, const SystemBand& lower_band) {
    constexpr int kRowSampleCols = 160;
    constexpr int kSegmentRows = 24;
    if (upper_sample.empty() || lower_sample.empty()) {
        return -1.0;
    }
    const GrayImage a = column_sample(upper_sample, kRowSampleCols);
    const GrayImage b = column_sample(lower_sample, kRowSampleCols);
    if (a.empty() || b.empty()) {
        return -1.0;
    }
    const int upper_start = std::clamp(upper_band.first_line - upper_band.y0, 0, a.height - 1);
    const int lower_start = std::clamp(lower_band.first_line - lower_band.y0, 0, b.height - 1);
    const int rows = std::min(a.height - upper_start, b.height - lower_start);
    const int cols = std::min(a.width, b.width);
    if (rows < kSegmentRows || cols < 8) {
        return -1.0;
    }
    const auto is_line_row = [cols](const GrayImage& image, int y) {
        int dark = 0;
        for (int x = 0; x < cols; ++x) {
            dark += image.at(x, y) < 200 ? 1 : 0;
        }
        return dark * 100 >= cols * 35;
    };
    std::vector<double> segment_scores;
    for (int segment_begin = 0; segment_begin < rows; segment_begin += kSegmentRows) {
        const int segment_end = std::min(rows, segment_begin + kSegmentRows);
        double sum_a = 0.0;
        double sum_b = 0.0;
        double sq_a = 0.0;
        double sq_b = 0.0;
        double cross = 0.0;
        std::size_t count = 0;
        for (int y = segment_begin; y < segment_end; ++y) {
            const int upper_y = upper_start + y;
            const int lower_y = lower_start + y;
            if (is_line_row(a, upper_y) || is_line_row(b, lower_y)) {
                continue;
            }
            for (int x = 0; x < cols; ++x) {
                const double va = static_cast<double>(a.at(x, upper_y));
                const double vb = static_cast<double>(b.at(x, lower_y));
                sum_a += va;
                sum_b += vb;
                sq_a += va * va;
                sq_b += vb * vb;
                cross += va * vb;
                ++count;
            }
        }
        if (count < 50) {
            continue;
        }
        const double inv = 1.0 / static_cast<double>(count);
        const double mean_a = sum_a * inv;
        const double mean_b = sum_b * inv;
        const double var_a = std::max(0.0, sq_a * inv - mean_a * mean_a);
        const double var_b = std::max(0.0, sq_b * inv - mean_b * mean_b);
        if (var_a < 1e-6 || var_b < 1e-6) {
            continue;
        }
        segment_scores.push_back((cross * inv - mean_a * mean_b) / std::sqrt(var_a * var_b));
    }
    if (segment_scores.size() < 3) {
        return -1.0;
    }
    std::sort(segment_scores.begin(), segment_scores.end());
    const std::size_t middle = segment_scores.size() / 2;
    if (segment_scores.size() % 2 == 1) {
        return segment_scores[middle];
    }
    return (segment_scores[middle - 1] + segment_scores[middle]) / 2.0;
}

double row_number_ncc(const GrayImage& upper_sample, const SystemBand& upper_band,
                      bool upper_has_number_row, const GrayImage& lower_sample,
                      const SystemBand& lower_band, bool lower_has_number_row) {
    constexpr int kNumberStripRows = 36;
    // 号行被帧顶切掉的一侧不能当“号行”比（由调用方标记；合并行的号行来自上帧，是完整的）。
    if (!upper_has_number_row || !lower_has_number_row) {
        return -2.0;
    }
    const int upper_strip = std::min(upper_band.first_line - upper_band.y0, kNumberStripRows);
    const int lower_strip = std::min(lower_band.first_line - lower_band.y0, kNumberStripRows);
    if (upper_strip < 8 || lower_strip < 8) {
        return -2.0;
    }
    const int rows = std::min({upper_strip, lower_strip, upper_sample.height, lower_sample.height});
    if (rows < 8) {
        return -2.0;
    }
    const GrayImage a = column_sample(upper_sample, 160);
    const GrayImage b = column_sample(lower_sample, 160);
    if (a.empty() || b.empty()) {
        return -2.0;
    }
    const int cols = std::min(a.width, b.width);
    double sum_a = 0.0;
    double sum_b = 0.0;
    double sq_a = 0.0;
    double sq_b = 0.0;
    double cross = 0.0;
    const std::size_t count = static_cast<std::size_t>(rows) * static_cast<std::size_t>(cols);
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
    const double inv = 1.0 / static_cast<double>(count);
    const double mean_a = sum_a * inv;
    const double mean_b = sum_b * inv;
    const double var_a = std::max(0.0, sq_a * inv - mean_a * mean_a);
    const double var_b = std::max(0.0, sq_b * inv - mean_b * mean_b);
    if (var_a < 1e-6 || var_b < 1e-6) {
        return -1.0;
    }
    return (cross * inv - mean_a * mean_b) / std::sqrt(var_a * var_b);
}

bool row_structure_compatible(const SystemBand& a, const SystemBand& b) {
    if (a.staff_lines != b.staff_lines || std::abs(a.tab_lines - b.tab_lines) > 1) {
        return false;
    }
    const auto spacing_of = [](const SystemBand& band) {
        const std::vector<int>& centers = band.first_line_centers;
        if (centers.size() < 2) {
            return 0.0;
        }
        std::vector<int> gaps;
        gaps.reserve(centers.size() - 1);
        for (std::size_t index = 1; index < centers.size(); ++index) {
            gaps.push_back(centers[index] - centers[index - 1]);
        }
        std::sort(gaps.begin(), gaps.end());
        const std::size_t middle = gaps.size() / 2;
        if (gaps.size() % 2 == 1) {
            return static_cast<double>(gaps[middle]);
        }
        return (static_cast<double>(gaps[middle - 1]) + static_cast<double>(gaps[middle])) / 2.0;
    };
    const double spacing_a = spacing_of(a);
    const double spacing_b = spacing_of(b);
    if (spacing_a > 0.0 && spacing_b > 0.0 &&
        std::fabs(spacing_a - spacing_b) > kRowDupMaxDegDelta) {
        return false;
    }
    const int height_a = a.y1 - a.y0;
    const int height_b = b.y1 - b.y0;
    if (height_a <= 0 || height_b <= 0) {
        return false;
    }
    const double ratio = static_cast<double>(height_a) / static_cast<double>(height_b);
    return ratio >= kRowDupMinHeightRatio && ratio <= kRowDupMaxHeightRatio;
}

}  // namespace aiaomr::purify::detail
