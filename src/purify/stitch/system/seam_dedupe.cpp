#include "../system_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "../../internal/image_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

// ---- 行模式与旧路径重复行去重共用的行级判据 ----
// 去重判据里“行结构一致”的容差。
constexpr double kRowDupMaxDegDelta = 1.0;
constexpr double kRowDupMinHeightRatio = 0.85;
constexpr double kRowDupMaxHeightRatio = 1.20;

} // namespace

GrayImage column_sample(const GrayImage& gray, int max_cols) {
    if (gray.empty() || max_cols <= 0) {
        return GrayImage{};
    }
    const int stride = std::max(1, (gray.width + max_cols - 1) / max_cols);
    GrayImage out;
    out.width = (gray.width + stride - 1) / stride;
    out.height = gray.height;
    out.pixels.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height));
    for (int y = 0; y < out.height; ++y) {
        for (int x = 0; x < out.width; ++x) {
            out.pixels[static_cast<std::size_t>(y) * out.width + x] =
                gray.pixels[gray.index(std::min(gray.width - 1, x * stride), y)];
        }
    }
    return out;
}

RowNccWindow row_ncc_window(const GrayImage& a, const GrayImage& b, int start_a, int start_b,
                            int rows, int columns) {
    RowNccWindow result;
    if (rows <= 0 || columns <= 0) {
        return result;
    }
    const auto is_line_row = [columns](const GrayImage& image, int y) {
        int dark = 0;
        for (int x = 0; x < columns; ++x) {
            dark += image.at(x, y) < 200 ? 1 : 0;
        }
        return dark * 100 >= columns * 35;
    };
    double sum_a = 0.0;
    double sum_b = 0.0;
    double sq_a = 0.0;
    double sq_b = 0.0;
    double cross = 0.0;
    std::size_t count = 0;
    for (int y = 0; y < rows; ++y) {
        const int upper_y = start_a + y;
        const int lower_y = start_b + y;
        if (is_line_row(a, upper_y) || is_line_row(b, lower_y)) {
            continue;
        }
        for (int x = 0; x < columns; ++x) {
            const double value_a = static_cast<double>(a.at(x, upper_y));
            const double value_b = static_cast<double>(b.at(x, lower_y));
            sum_a += value_a;
            sum_b += value_b;
            sq_a += value_a * value_a;
            sq_b += value_b * value_b;
            cross += value_a * value_b;
            ++count;
        }
    }
    result.samples = count;
    if (count == 0) {
        return result;
    }
    const double inv = 1.0 / static_cast<double>(count);
    const double mean_a = sum_a * inv;
    const double mean_b = sum_b * inv;
    const double var_a = std::max(0.0, sq_a * inv - mean_a * mean_a);
    const double var_b = std::max(0.0, sq_b * inv - mean_b * mean_b);
    if (var_a < 1e-6 || var_b < 1e-6) {
        return result;
    }
    result.ncc = (cross * inv - mean_a * mean_b) / std::sqrt(var_a * var_b);
    return result;
}

// 行内容 NCC：从五线第一根线（first_line）往下对齐，按 24 行一段算 NCC 后取中位数。
// - 从 first_line 对齐（不是带顶）：兼容被帧顶切掉号行的完整行；
// - 去掉“整行都是谱线”的行：staff/TAB 横线在任意两条系统行里几乎相同，直接 NCC 会虚高；
// - 取分段中位数：视频截图带播放器进度条/高亮/浮层文字，少数行被污染时中位数仍稳定；
// - 搜索小范围行偏移：两帧的 first_line 都是检测值，常差 1–3px；像素级 NCC 对细音符线
//   极敏感，差 1px 就能把同一条系统压到 0.2。只搜小范围，避免靠“错一行”对上别的系统。
double row_content_ncc(const GrayImage& upper_sample, const SystemBand& upper_band,
                       const GrayImage& lower_sample, const SystemBand& lower_band) {
    constexpr int kRowSampleCols = 160;
    constexpr int kSegmentRows = 24;
    constexpr int kMaxRowShift = 6;
    if (upper_sample.empty() || lower_sample.empty()) {
        return -1.0;
    }
    const GrayImage a = column_sample(upper_sample, kRowSampleCols);
    const GrayImage b = column_sample(lower_sample, kRowSampleCols);
    if (a.empty() || b.empty()) {
        return -1.0;
    }
    const int base_upper = std::clamp(upper_band.first_line - upper_band.y0, 0, a.height - 1);
    const int base_lower = std::clamp(lower_band.first_line - lower_band.y0, 0, b.height - 1);
    const int cols = std::min(a.width, b.width);
    if (cols < 8) {
        return -1.0;
    }
    double best_score = -1.0;
    int best_abs_shift = kMaxRowShift + 1;
    for (int shift = -kMaxRowShift; shift <= kMaxRowShift; ++shift) {
        const int upper_start = base_upper + shift;
        const int lower_start = base_lower;
        if (upper_start < 0 || upper_start >= a.height || lower_start >= b.height) {
            continue;
        }
        const int rows = std::min(a.height - upper_start, b.height - lower_start);
        if (rows < kSegmentRows) {
            continue;
        }
        std::vector<double> segment_scores;
        for (int segment_begin = 0; segment_begin < rows; segment_begin += kSegmentRows) {
            const int segment_end = std::min(rows, segment_begin + kSegmentRows);
            const RowNccWindow window =
                row_ncc_window(a, b, upper_start + segment_begin, lower_start + segment_begin,
                               segment_end - segment_begin, cols);
            if (window.samples < 50 || window.ncc < 0.0) {
                continue;
            }
            segment_scores.push_back(window.ncc);
        }
        if (segment_scores.size() < 3) {
            continue;
        }
        std::sort(segment_scores.begin(), segment_scores.end());
        const std::size_t middle = segment_scores.size() / 2;
        const double score = segment_scores.size() % 2 == 1
                                 ? segment_scores[middle]
                                 : (segment_scores[middle - 1] + segment_scores[middle]) / 2.0;
        const int abs_shift = std::abs(shift);
        if (score > best_score + 1e-6 ||
            (std::abs(score - best_score) <= 1e-6 && abs_shift < best_abs_shift)) {
            best_score = score;
            best_abs_shift = abs_shift;
        }
    }
    return best_score;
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
    const int max_rows =
        std::min({upper_strip, lower_strip, upper_sample.height, lower_sample.height});
    if (max_rows < 8) {
        return -2.0;
    }
    const GrayImage a = column_sample(upper_sample, 160);
    const GrayImage b = column_sample(lower_sample, 160);
    if (a.empty() || b.empty()) {
        return -2.0;
    }
    const int cols = std::min(a.width, b.width);
    // 号行也有 1–3px 的检测/裁切偏移；与行内容一样先做小范围行对齐。
    constexpr int kMaxRowShift = 6;
    double best = -1.0;
    int best_abs_shift = kMaxRowShift + 1;
    const auto window_ncc = [&a, &b, cols](int start_a, int start_b, int rows) {
        double sum_a = 0.0;
        double sum_b = 0.0;
        double sq_a = 0.0;
        double sq_b = 0.0;
        double cross = 0.0;
        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < cols; ++x) {
                const double va = static_cast<double>(a.at(x, start_a + y));
                const double vb = static_cast<double>(b.at(x, start_b + y));
                sum_a += va;
                sum_b += vb;
                sq_a += va * va;
                sq_b += vb * vb;
                cross += va * vb;
            }
        }
    }
    return best;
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

} // namespace aiaomr::purify::detail
