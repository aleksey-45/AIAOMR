#include "../system_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

#include "../../internal/image_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

// ---- 行模式与旧路径重复行去重共用的行级判据 ----
// 去重判据里“行结构一致”的容差。
constexpr double kRowDupMaxDegDelta = 1.0;
constexpr double kRowDupMinHeightRatio = 0.85;
constexpr double kRowDupMaxHeightRatio = 1.20;
// 同一行的内容/号行 NCC 门槛共用 ../system_internal.hpp；号行不可用时内容要求更严格。
constexpr double kRowDupContentWithoutNumberNcc = 0.93;
// 帧边残带缺一根 staff 线时证据更弱：号行必须可用且分数更高，内容也更严。
constexpr double kRowDupClippedContentNcc = 0.95;
constexpr double kRowDupClippedNumberNcc = 0.88;
constexpr int kRowDupClippedPhasePx = 3;
// C3-noise 行样本平滑核半宽（5×5 盒式）：噪声方差压到 1/25，仍为固定 px 核、未随 deg/scale
// 推导；PX-1 记 legacy_fixed_kernel（见 PX-1 清单），待按线距/尺度迁移。
constexpr int kRowNoiseSmoothHalfSpanPx = 2;
// 行匹配/号行 NCC 的列采样上限（行比较只压列、保留原始行数）。
constexpr int kRowSampleCols = 160;

// 行比较只取页面中部：视频截图/扫描页左右边缘常有页框、滚动条、水印等 UI 边条，
// 它们不是谱面内容，且在不同帧/裁切/旋转后的宽度与位置会变化，会把整行 NCC 拉低
// （旋转救回后的帧左右边条不对称，曾让相邻帧重叠带匹配失败而多出重复系统）。
// 采样后每侧忽略总列宽的 1/64（约 1.6% 页宽：2600px 宽时 2 列 ≈ 34px）；页面太窄时不裁。
int row_compare_edge_cols(int sampled_cols) {
    return sampled_cols >= 64 ? sampled_cols / 64 : 0;
}

// 行内容 NCC 的取值先做 (2·half+1)² 均值：相邻帧各自带独立传感器/高斯噪声时，逐像素灰度相关
// 会被噪声方差压低（hanabi noise: 同一行 σ8 0.966→0.776、σ15→0.524），而行结构/音符位置
// 并没有变。盒式均值把独立噪声方差压到 1/25，成块的谱线/音符/数字仍保留；谱线行判据
// 仍用原始样本（见 row_content_ncc_impl），避免平滑把 1px 线行抬到暗门之外。
// 只对列采样后的列做平滑：列采样取整列，盒式均值可与采样交换顺序——先对每个被采样列做
// 横向 5 像素盒和，再沿 y 做与整幅平滑相同的 5 行滑动和，逐像素整数结果不变（整数加法
// 可交换/结合），省掉整幅 W×H 平滑、中间缓冲与再采样。
GrayImage smoothed_column_sample(const GrayImage& sample, int max_cols) {
    if (sample.empty() || max_cols <= 0) {
        return GrayImage{};
    }
    constexpr int half = kRowNoiseSmoothHalfSpanPx;
    const int kernel_area = (2 * half + 1) * (2 * half + 1);
    const int rounding = kernel_area / 2;
    const int stride = std::max(1, (sample.width + max_cols - 1) / max_cols);
    GrayImage out;
    out.width = (sample.width + stride - 1) / stride;
    out.height = sample.height;
    out.pixels.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height));
    std::vector<int> horizontal(static_cast<std::size_t>(sample.height));
    for (int out_x = 0; out_x < out.width; ++out_x) {
        const int source_x = std::min(sample.width - 1, out_x * stride);
        for (int y = 0; y < sample.height; ++y) {
            const uint8_t* row = sample.pixels.data() + static_cast<std::size_t>(y) * sample.width;
            int sum = 0;
            for (int dx = -half; dx <= half; ++dx) {
                sum += row[std::clamp(source_x + dx, 0, sample.width - 1)];
            }
            horizontal[static_cast<std::size_t>(y)] = sum;
        }
        int sum = 0;
        for (int dy = -half; dy <= half; ++dy) {
            sum += horizontal[static_cast<std::size_t>(std::clamp(dy, 0, sample.height - 1))];
        }
        out.pixels[static_cast<std::size_t>(out_x)] =
            static_cast<uint8_t>((sum + rounding) / kernel_area);
        for (int y = 1; y < sample.height; ++y) {
            sum += horizontal[static_cast<std::size_t>(std::min(sample.height - 1, y + half))] -
                   horizontal[static_cast<std::size_t>(std::max(0, y - half - 1))];
            out.pixels[static_cast<std::size_t>(y) * out.width + out_x] =
                static_cast<uint8_t>((sum + rounding) / kernel_area);
        }
    }
    return out;
}

// 行匹配输入：160 列原始样本（线行判定/号行 NCC）+ 160 列平滑样本（内容 NCC 取值）。
BandRowSample make_row_sample(const GrayImage& sample, int first_line) {
    BandRowSample out;
    out.raw = column_sample(sample, kRowSampleCols);
    out.smooth = smoothed_column_sample(sample, kRowSampleCols);
    out.first_line = first_line;
    return out;
}

// 号行 NCC 只用原始样本：不要为它平滑。
BandRowSample make_row_raw_sample(const GrayImage& sample, int first_line) {
    BandRowSample out;
    out.raw = column_sample(sample, kRowSampleCols);
    out.first_line = first_line;
    return out;
}

// 取/建带的行匹配输入：system 路径的槽位由 FrameBandsCache 提供（同一带只算一次，
// build/dedupe 共用），row 路径用调用方局部槽。
const BandRowSample& row_match_input(const FrameBands& frame, std::size_t band,
                                     FrameBandsCache::Band& slot) {
    if (!slot.row_sample) {
        const int first_line = frame.bands[band].first_line - frame.sample_offsets.at(band);
        slot.row_sample = make_row_sample(frame.samples[band], first_line);
    }
    return *slot.row_sample;
}

double median_line_spacing(const std::vector<int>& centers) {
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
}

// 只放行帧底切残、缺一根 staff 线、且号行完整的残带（前缀）。
// 号行高度（first_line 距带顶）是方向锚点；TAB 块缺失是残带特征。
bool clipped_line_gap_compatible(const SystemBand& a, const SystemBand& b) {
    const bool a_clipped = a.clip_edge != ClipEdge::kNone;
    const bool b_clipped = b.clip_edge != ClipEdge::kNone;
    if (a_clipped == b_clipped) {
        return false;
    }
    const SystemBand& clipped = a_clipped ? a : b;
    const SystemBand& complete = a_clipped ? b : a;
    if (clipped.clip_edge != ClipEdge::kBottom || clipped.tab_lines != 0 ||
        complete.tab_lines < 3) {
        return false;
    }
    if (std::abs(clipped.staff_lines - complete.staff_lines) != 1 ||
        std::min(clipped.staff_lines, complete.staff_lines) < 3) {
        return false;
    }
    if (clipped.first_line_centers.size() < 2 || complete.first_line_centers.size() < 2) {
        return false;
    }
    const double spacing_clipped = median_line_spacing(clipped.first_line_centers);
    const double spacing_complete = median_line_spacing(complete.first_line_centers);
    if (spacing_clipped <= 0.0 || spacing_complete <= 0.0 ||
        std::fabs(spacing_clipped - spacing_complete) > kRowDupMaxDegDelta) {
        return false;
    }
    if (std::abs((clipped.first_line - clipped.y0) - (complete.first_line - complete.y0)) >
        kRowDupClippedPhasePx) {
        return false;
    }
    return (clipped.y1 - clipped.y0) < (complete.y1 - complete.y0);
}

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

namespace {

// 谱线行判据用 line_a/line_b（原始灰度），参与相关的是 value_a/value_b（可为平滑样本）。
RowNccWindow row_ncc_window_values(const GrayImage& line_a, const GrayImage& line_b,
                                   const GrayImage& value_a, const GrayImage& value_b, int start_a,
                                   int start_b, int rows, int columns, int column_offset) {
    RowNccWindow result;
    if (rows <= 0 || columns <= 0) {
        return result;
    }
    const auto is_line_row = [columns, column_offset](const GrayImage& image, int y) {
        int dark = 0;
        for (int x = column_offset; x < column_offset + columns; ++x) {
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
        if (is_line_row(line_a, upper_y) || is_line_row(line_b, lower_y)) {
            continue;
        }
        for (int x = column_offset; x < column_offset + columns; ++x) {
            const double va = static_cast<double>(value_a.at(x, upper_y));
            const double vb = static_cast<double>(value_b.at(x, lower_y));
            sum_a += va;
            sum_b += vb;
            sq_a += va * va;
            sq_b += vb * vb;
            cross += va * vb;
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

} // namespace

RowNccWindow row_ncc_window_with_offset(const GrayImage& a, const GrayImage& b, int start_a,
                                        int start_b, int rows, int columns, int column_offset) {
    return row_ncc_window_values(a, b, a, b, start_a, start_b, rows, columns, column_offset);
}

RowNccWindow row_ncc_window(const GrayImage& a, const GrayImage& b, int start_a, int start_b,
                            int rows, int columns) {
    return row_ncc_window_with_offset(a, b, start_a, start_b, rows, columns, 0);
}

// 行内容 NCC：从五线第一根线（first_line）往下对齐，按 24 行一段算 NCC 后取中位数。
// - 从 first_line 对齐（不是带顶）：兼容被帧顶切掉号行的完整行；
// - 去掉“整行都是谱线”的行：staff/TAB 横线在任意两条系统行里几乎相同，直接 NCC 会虚高；
// - 取分段中位数：视频截图带播放器进度条/高亮/浮层文字，少数行被污染时中位数仍稳定；
// - 搜索小范围行偏移：两帧的 first_line 都是检测值，常差 1–3px；像素级 NCC 对细音符线
//   极敏感，差 1px 就能把同一条系统压到 0.2。只搜小范围，避免靠“错一行”对上别的系统。
namespace {
int dark_in_row(const GrayImage& image, int y, int edge_cols, int cols) {
    int dark = 0;
    for (int x = edge_cols; x < edge_cols + cols; ++x) {
        dark += image.at(x, y) < 200 ? 1 : 0;
    }
    return dark;
}

// 逐行统计只与样本和列窗口有关；同一对样本的 13 个 shift 复用，避免每段重复
// 扫描全部像素与谱线行判据。整数累加在 double 中可精确表示，结果与逐像素求和一致。
RowStats build_row_stats(const GrayImage& line_source, const GrayImage& value, int edge_cols,
                         int cols) {
    RowStats stats;
    stats.sum.resize(static_cast<std::size_t>(value.height), 0);
    stats.sq.resize(static_cast<std::size_t>(value.height), 0);
    stats.line.resize(static_cast<std::size_t>(value.height), 0);
    stats.dark.resize(static_cast<std::size_t>(value.height), 0);
    for (int y = 0; y < value.height; ++y) {
        const int dark = dark_in_row(line_source, y, edge_cols, cols);
        stats.dark[static_cast<std::size_t>(y)] = dark;
        stats.line[static_cast<std::size_t>(y)] = dark * 100 >= cols * 35 ? 1 : 0;
        const uint8_t* row = value.pixels.data() + value.index(edge_cols, y);
        int sum = 0;
        int sq = 0;
        for (int x = 0; x < cols; ++x) {
            const int pixel = row[x];
            sum += pixel;
            sq += pixel * pixel;
        }
        stats.sum[static_cast<std::size_t>(y)] = sum;
        stats.sq[static_cast<std::size_t>(y)] = sq;
    }
    return stats;
}

// 取/建带的逐行统计缓存：内容 NCC 用 (raw 线行, smooth 取值)，号行 NCC 用 (raw, raw)；
// 键为公共列窗 (edge_cols, cols)，同一带在 build/dedupe 的多次配对里复用同一份数组。
const RowStats& row_stats_cached(const BandRowSample& sample, FrameBandsCache::Band& cache,
                                 bool raw_value, int edge_cols, int cols) {
    std::optional<RowStats>& slot = raw_value ? cache.number_stats : cache.content_stats;
    if (!slot || slot->edge_cols != edge_cols || slot->cols != cols) {
        slot = build_row_stats(sample.raw, raw_value ? sample.raw : sample.smooth, edge_cols, cols);
        slot->edge_cols = edge_cols;
        slot->cols = cols;
    }
    return *slot;
}

double ncc_from_sums(int count, long long sum_a, long long sum_b, long long sq_a, long long sq_b,
                     long long cross) {
    if (count <= 0) {
        return -1.0;
    }
    const double inv = 1.0 / static_cast<double>(count);
    const double mean_a = static_cast<double>(sum_a) * inv;
    const double mean_b = static_cast<double>(sum_b) * inv;
    const double var_a = std::max(0.0, static_cast<double>(sq_a) * inv - mean_a * mean_a);
    const double var_b = std::max(0.0, static_cast<double>(sq_b) * inv - mean_b * mean_b);
    if (var_a < 1e-6 || var_b < 1e-6) {
        return -1.0;
    }
    return (static_cast<double>(cross) * inv - mean_a * mean_b) / std::sqrt(var_a * var_b);
}

double row_content_ncc_impl(const BandRowSample& upper, FrameBandsCache::Band& upper_cache,
                            const BandRowSample& lower, FrameBandsCache::Band& lower_cache,
                            int min_segments) {
    constexpr int kSegmentRows = 24;
    constexpr int kMaxRowShift = 6;
    if (upper.raw.empty() || lower.raw.empty() || upper.smooth.empty() || lower.smooth.empty()) {
        return -1.0;
    }
    const GrayImage& a = upper.smooth;
    const GrayImage& b = lower.smooth;
    const int base_upper = std::clamp(upper.first_line, 0, a.height - 1);
    const int base_lower = std::clamp(lower.first_line, 0, b.height - 1);
    const int sampled_cols = std::min(a.width, b.width);
    const int edge_cols = row_compare_edge_cols(sampled_cols);
    const int cols = sampled_cols - 2 * edge_cols;
    if (cols < 8) {
        return -1.0;
    }
    const RowStats& stats_upper = row_stats_cached(upper, upper_cache, false, edge_cols, cols);
    const RowStats& stats_lower = row_stats_cached(lower, lower_cache, false, edge_cols, cols);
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
            int count = 0;
            long long sum_a = 0;
            long long sum_b = 0;
            long long sq_a = 0;
            long long sq_b = 0;
            long long cross = 0;
            for (int y = 0; y < segment_end - segment_begin; ++y) {
                const int upper_y = upper_start + segment_begin + y;
                const int lower_y = lower_start + segment_begin + y;
                if (stats_upper.line[static_cast<std::size_t>(upper_y)] != 0 ||
                    stats_lower.line[static_cast<std::size_t>(lower_y)] != 0) {
                    continue;
                }
                sum_a += stats_upper.sum[static_cast<std::size_t>(upper_y)];
                sum_b += stats_lower.sum[static_cast<std::size_t>(lower_y)];
                sq_a += stats_upper.sq[static_cast<std::size_t>(upper_y)];
                sq_b += stats_lower.sq[static_cast<std::size_t>(lower_y)];
                count += cols;
                const uint8_t* row_a = a.pixels.data() + a.index(edge_cols, upper_y);
                const uint8_t* row_b = b.pixels.data() + b.index(edge_cols, lower_y);
                for (int x = 0; x < cols; ++x) {
                    cross += static_cast<int>(row_a[x]) * static_cast<int>(row_b[x]);
                }
            }
            if (count < 50) {
                continue;
            }
            const double score = ncc_from_sums(count, sum_a, sum_b, sq_a, sq_b, cross);
            if (score < 0.0) {
                continue;
            }
            segment_scores.push_back(score);
        }
        if (static_cast<int>(segment_scores.size()) < min_segments) {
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
} // namespace

double row_content_ncc(const GrayImage& upper_sample, const SystemBand& upper_band,
                       const GrayImage& lower_sample, const SystemBand& lower_band) {
    FrameBandsCache::Band upper_cache;
    FrameBandsCache::Band lower_cache;
    return row_content_ncc_impl(
        make_row_sample(upper_sample, upper_band.first_line - upper_band.y0), upper_cache,
        make_row_sample(lower_sample, lower_band.first_line - lower_band.y0), lower_cache, 3);
}

namespace {
double row_number_ncc_impl(const BandRowSample& upper, FrameBandsCache::Band& upper_cache,
                           bool upper_has_number_row, const BandRowSample& lower,
                           FrameBandsCache::Band& lower_cache, bool lower_has_number_row) {
    constexpr int kNumberStripRows = 36;
    // 号行被帧顶切掉的一侧不能当“号行”比（由调用方标记；合并行的号行来自上帧，是完整的）。
    if (!upper_has_number_row || !lower_has_number_row) {
        return -2.0;
    }
    const int upper_strip = std::min(upper.first_line, kNumberStripRows);
    const int lower_strip = std::min(lower.first_line, kNumberStripRows);
    if (upper_strip < 8 || lower_strip < 8) {
        return -2.0;
    }
    // 号行以 first_line 为基准对齐：两侧样本首行（含检测余量）不同，从样本顶起比会
    // 把公共号行削短到 <8 行，正确偏移直接落进搜索窗之外。
    const int strip_rows = std::min({upper_strip, lower_strip, upper.raw.height, lower.raw.height});
    if (strip_rows < 8) {
        return -2.0;
    }
    const int upper_base = upper_strip - strip_rows;
    const int lower_base = lower_strip - strip_rows;
    const GrayImage& a = upper.raw;
    const GrayImage& b = lower.raw;
    if (a.empty() || b.empty()) {
        return -2.0;
    }
    const int sampled_cols = std::min(a.width, b.width);
    const int edge_cols = row_compare_edge_cols(sampled_cols);
    const int cols = sampled_cols - 2 * edge_cols;
    if (cols < 8) {
        return -2.0;
    }
    const RowStats& stats_upper = row_stats_cached(upper, upper_cache, true, edge_cols, cols);
    const RowStats& stats_lower = row_stats_cached(lower, lower_cache, true, edge_cols, cols);
    // 一侧号行墨量不到另一侧一半：该侧号行被遮挡/裁掉（旋转后帧顶/水印），NCC 没有比较
    // 意义，按“号行不可用”交给内容门（≥0.93）；否则半截号行会把同一行误判成号不同。
    int upper_ink = 0;
    int lower_ink = 0;
    for (int y = 0; y < strip_rows; ++y) {
        upper_ink += stats_upper.dark[static_cast<std::size_t>(upper_base + y)];
        lower_ink += stats_lower.dark[static_cast<std::size_t>(lower_base + y)];
    }
    if (upper_ink * 2 < lower_ink || lower_ink * 2 < upper_ink) {
        return -2.0;
    }
    // 号行也有 1–3px 的检测/裁切偏移；与行内容一样先做小范围行对齐。
    constexpr int kMaxRowShift = 6;
    double best = -1.0;
    int best_abs_shift = kMaxRowShift + 1;
    const auto window_ncc = [&a, &b, cols, edge_cols, &stats_upper,
                             &stats_lower](int start_a, int start_b, int rows) {
        long long sum_a = 0;
        long long sum_b = 0;
        long long sq_a = 0;
        long long sq_b = 0;
        long long cross = 0;
        for (int y = 0; y < rows; ++y) {
            const int upper_y = start_a + y;
            const int lower_y = start_b + y;
            sum_a += stats_upper.sum[static_cast<std::size_t>(upper_y)];
            sum_b += stats_lower.sum[static_cast<std::size_t>(lower_y)];
            sq_a += stats_upper.sq[static_cast<std::size_t>(upper_y)];
            sq_b += stats_lower.sq[static_cast<std::size_t>(lower_y)];
            const uint8_t* row_a = a.pixels.data() + a.index(edge_cols, upper_y);
            const uint8_t* row_b = b.pixels.data() + b.index(edge_cols, lower_y);
            for (int x = 0; x < cols; ++x) {
                cross += static_cast<int>(row_a[x]) * static_cast<int>(row_b[x]);
            }
        }
        return ncc_from_sums(rows * cols, sum_a, sum_b, sq_a, sq_b, cross);
    };
    for (int shift = -kMaxRowShift; shift <= kMaxRowShift; ++shift) {
        const int start_a = upper_base + shift;
        const int start_b = lower_base;
        if (start_a < 0 || start_a >= a.height || start_b >= b.height) {
            continue;
        }
        const int rows =
            std::min({strip_rows - std::abs(shift), a.height - start_a, b.height - start_b});
        if (rows < 8) {
            continue;
        }
        const double score = window_ncc(start_a, start_b, rows);
        const int abs_shift = std::abs(shift);
        if (score > best + 1e-6 || (std::abs(score - best) <= 1e-6 && abs_shift < best_abs_shift)) {
            best = score;
            best_abs_shift = abs_shift;
        }
    }
    return best;
}

} // namespace

double row_number_ncc(const GrayImage& upper_sample, const SystemBand& upper_band,
                      bool upper_has_number_row, const GrayImage& lower_sample,
                      const SystemBand& lower_band, bool lower_has_number_row) {
    if (!upper_has_number_row || !lower_has_number_row) {
        return -2.0;
    }
    FrameBandsCache::Band upper_cache;
    FrameBandsCache::Band lower_cache;
    return row_number_ncc_impl(
        make_row_raw_sample(upper_sample, upper_band.first_line - upper_band.y0), upper_cache,
        upper_has_number_row,
        make_row_raw_sample(lower_sample, lower_band.first_line - lower_band.y0), lower_cache,
        lower_has_number_row);
}

bool row_structure_compatible(const SystemBand& a, const SystemBand& b) {
    if (a.staff_lines != b.staff_lines || std::abs(a.tab_lines - b.tab_lines) > 1) {
        return false;
    }
    const double spacing_a = median_line_spacing(a.first_line_centers);
    const double spacing_b = median_line_spacing(b.first_line_centers);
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

namespace {

RowMatch match_row_bands_impl(const FrameBands& upper, std::size_t upper_band,
                              const FrameBands& lower, std::size_t lower_band,
                              bool allow_staff_line_gap, FrameBandsCache* cache,
                              std::size_t upper_frame, std::size_t lower_frame) {
    RowMatch match;
    const SystemBand& a = upper.bands[upper_band];
    const SystemBand& b = lower.bands[lower_band];
    // 帧底/帧顶切残的副本只缺一侧块（staff 或 TAB），与完整副本仍属同一系统；
    // 结构判定放行这种“一侧完整”的配对，内容 NCC 只比公共的 staff 行，足以排除不同行。
    // TAB 也可能只被切掉一半（4 根里剩 2 根），此时 tab_lines 差 >1，不能靠行结构判等；
    // 只对贴着页边、TAB 明显不全的残带放行，仍然由内容 NCC 确认同一行。
    const int fewer_tab = std::min(a.tab_lines, b.tab_lines);
    const int more_tab = std::max(a.tab_lines, b.tab_lines);
    const double spacing_a = median_line_spacing(a.first_line_centers);
    const double spacing_b = median_line_spacing(b.first_line_centers);
    const bool spacing_compatible = spacing_a <= 0.0 || spacing_b <= 0.0 ||
                                    std::fabs(spacing_a - spacing_b) <= kRowDupMaxDegDelta;
    const bool partial_tab_clipped =
        a.staff_lines == b.staff_lines && a.staff_lines >= 3 && fewer_tab > 0 && fewer_tab <= 2 &&
        more_tab >= 3 && spacing_compatible &&
        (a.clip_edge == ClipEdge::kBottom || b.clip_edge == ClipEdge::kBottom);
    const bool same_staff_clipped = a.staff_lines == b.staff_lines && a.staff_lines >= 3 &&
                                    (a.tab_lines == 0 || b.tab_lines == 0 || partial_tab_clipped);
    // 帧底切残还可能少检测到一根 staff 线；只在对齐证据（号行高度/线距）成立时放行。
    const bool staff_line_gap = allow_staff_line_gap && clipped_line_gap_compatible(a, b);
    if (!row_structure_compatible(a, b) && !same_staff_clipped && !staff_line_gap) {
        return match;
    }
    match.structure = true;
    match.staff_line_gap = staff_line_gap;
    // 160 列原始/平滑样本与样本内 first_line 每带只建一次，不再复制 band 造局部坐标视图；
    // system 路径的样本/逐行统计写进显式缓存，row 路径用局部槽现算。
    FrameBandsCache::Band upper_local;
    FrameBandsCache::Band lower_local;
    FrameBandsCache::Band& upper_slot =
        cache != nullptr ? cache->slot(upper, upper_frame, upper_band) : upper_local;
    FrameBandsCache::Band& lower_slot =
        cache != nullptr ? cache->slot(lower, lower_frame, lower_band) : lower_local;
    const BandRowSample& a_row = row_match_input(upper, upper_band, upper_slot);
    const BandRowSample& b_row = row_match_input(lower, lower_band, lower_slot);
    const int min_segments = (same_staff_clipped || staff_line_gap) ? 2 : 3;
    match.content = row_content_ncc_impl(a_row, upper_slot, b_row, lower_slot, min_segments);
    const auto has_number_row = [](const SystemBand& band) {
        return band.y0 > row_top_glue_px(band.y1 - band.y0);
    };
    match.number = row_number_ncc_impl(a_row, upper_slot, has_number_row(a), b_row, lower_slot,
                                       has_number_row(b));
    if (staff_line_gap) {
        match.matched =
            match.number >= kRowDupClippedNumberNcc && match.content >= kRowDupClippedContentNcc;
    } else if (partial_tab_clipped) {
        // 残侧的 TAB 块被切短，带顶/号行留白也跟着变，号行 NCC 不再可靠；
        // 这条路径已经用 staff 行数/线距 + tab 行数 + 贴边方向锁死候选，只看内容 NCC。
        match.matched = match.content >= kRowDupContentWithoutNumberNcc;
    } else {
        match.matched = match.number < 0.0 ? match.content >= kRowDupContentWithoutNumberNcc
                                           : (match.content >= kRowDupContentNcc &&
                                              match.number >= kRowDupNumberNcc);
    }
    return match;
}

} // namespace

RowMatch match_row_bands(const FrameBands& upper, std::size_t upper_band, const FrameBands& lower,
                         std::size_t lower_band, bool allow_staff_line_gap) {
    return match_row_bands_impl(upper, upper_band, lower, lower_band, allow_staff_line_gap, nullptr,
                                0, 0);
}

RowMatch match_row_bands_cached(const FrameBands& upper, std::size_t upper_band,
                                const FrameBands& lower, std::size_t lower_band,
                                bool allow_staff_line_gap, FrameBandsCache& cache,
                                std::size_t upper_frame, std::size_t lower_frame) {
    return match_row_bands_impl(upper, upper_band, lower, lower_band, allow_staff_line_gap, &cache,
                                upper_frame, lower_frame);
}

} // namespace aiaomr::purify::detail
