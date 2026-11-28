#include "system.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "../mask/overlay.hpp"
#include "system_internal.hpp"

namespace aiaomr::purify::detail {
namespace {

// 相邻系统带之间插入的空白行数（拼接输出）。
constexpr int kBandGapPx = 12;

// ---- P2.5 跨帧“同一条小节”的合并 ----
// 帧缝切在同一条系统中间时：上一帧底部只剩 1–2 根五线，带检测把它丢掉；下一帧首带贴
// 帧顶、号行被切。两帧系统带因此对不上（overlap_band_count==0），但内容仍在同一条系统的
// 上半/下半。对齐不用像素 NCC 搜索（重叠带小、行内容稀疏时相关峰平坦），改用**线网格**：
// 上帧末带之下检测到的 staff 线是第 1..p 线，下帧首带检出的 staff 线是被帧顶切剩的第
// (5−k+1)..5 线；两边共同线号的 u_i − l_i 就是帧偏移，残差 ≤2px 才认。灰度 NCC 只用来
// 在几个候选偏移里消歧、并作为置信度的次要项。
// 合并 = 上帧 [缺失带顶, 帧高−O+skip)（号行 + 系统上部线块）+ 下帧首带 [skip, out_y1)。
// 只按输入顺序合并，线网格/结构对不上就保留两条独立带（宁可重复，也不丢小节）。
constexpr double kMergeMinConfidence = 0.80;   // 合并置信度下限（契约 §5.1 初值）
constexpr int kMergeTopGluePx = 6;             // 下帧首带 y0 ≤ 该值：带贴帧顶、号行被切
constexpr int kMergeTailMinPx = 8;             // 上帧末带输出后至少留这么多行才可能有缺失带
constexpr int kMergeSplitTopPx = 6;            // 从下帧首线往上让出的半截号行行数
constexpr int kMergeMinOverlapRows = 8;        // 帧重叠少于此行数没有合并证据
constexpr int kMergeMinStripPx = 4;            // 缺失带最小高度（px）
constexpr int kVerifyGateRows = 40;            // 拼接点像素一致性校验的最小窗口（px）
constexpr int kStripMaxLines = 2;              // 缺失带最多含的线行数（再多说明吞进了整条系统）
constexpr int kCompleteStaffLines = 5;         // 合并后 staff 线数目标（契约 §5.1）
constexpr double kStripMaxFraction = 0.35;     // 缺失带高占上帧高的上限
constexpr double kMergeMinHeightRatio = 0.9;   // 合并带高 / 参考带高 的合理区间
constexpr double kMergeMaxHeightRatio = 1.9;
constexpr int kMergeMaxLineResidual = 2;       // 共同线号给出的偏移残差上限（px）
constexpr double kMergeDegTolerance = 1.0;     // 两侧线距中位数容差（整数取整会抖 0.5px）
constexpr double kMergeGridMinConfidence = 0.80;   // 线网格残差归一化后的置信度下限
constexpr double kMergePixelFloor = 0.60;      // 灰度 NCC 只作内容一致性下限（不作对齐）
constexpr double kMergeNccWeight = 0.25;       // NCC 在置信度里的权重（结构为主）

int band_extra_top(int source_height) {
    return std::max(24, static_cast<int>(std::lround(source_height * 0.06)));
}

int band_extra_bottom(int source_height) {
    return std::max(18, static_cast<int>(std::lround(source_height * 0.05)));
}

// 线距中位数；少于 2 根线返回 0。
double median_spacing(const std::vector<int>& centers) {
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

// 一次跨帧合并在输出序列里需要记住的证据：上帧缺失带行区间 + 下帧跳过的半截号行。
struct FrameMerge {
    bool candidate{false};   // 满足“贴边半系统”候选条件，尝试过合并
    bool merged{false};      // 合并成功
    int prefix_frame{-1};
    int prefix_y0{0};
    int prefix_y1{0};
    int skip{0};             // 下帧首带从该行开始取（跳过被切/偏亮的半截号行）
    int lower_y1{0};         // 下帧首带输出下边界（行区间 [skip, lower_y1)）
    int clamp_upper_y1{-1};  // 上帧末带输出下边界（避免把下条系统的号行算进上一条带）
    double confidence{0.0};
    int overlap_rows{0};
    int line_residual{0};    // 共同线号偏移的最大残差（px）
    double deg{0.0};         // 线距（px）
    double pixel_ncc{0.0};   // 对齐点灰度 NCC（辅助证据，不参与对齐）
    std::string reason;      // candidate && !merged 时的原因
};

FrameMerge plan_frame_merge(std::span<const common::Image> images,
                            const std::vector<FrameBands>& frames, std::size_t upper_index,
                            std::size_t lower_index) {
    FrameMerge plan;
    const FrameBands& upper_bands = frames[upper_index];
    const FrameBands& lower_bands = frames[lower_index];
    if (upper_bands.bands.empty() || lower_bands.bands.empty()) {
        return plan;
    }
    const SystemBand& last = upper_bands.bands.back();
    const SystemBand& first = lower_bands.bands.front();
    const common::Image& upper_image = images[upper_index];
    const common::Image& lower_image = images[lower_index];
    const int upper_height = upper_image.height;
    const int lower_height = lower_image.height;
    // 候选：下帧首带贴帧顶（号行被切），且上帧末带输出之后还有内容尾巴。
    if (first.y0 > kMergeTopGluePx) {
        return plan;
    }
    const int upper_out_y1 = std::min(upper_height, last.y1 + band_extra_bottom(upper_height));
    if (upper_out_y1 >= upper_height - kMergeTailMinPx) {
        return plan;
    }
    plan.candidate = true;
    const GrayImage upper_gray = to_gray(upper_image);
    const GrayImage lower_gray = to_gray(lower_image);
    // ① 线网格：下帧首带检出的 staff 线是帧顶切剩的下面 k 根，编号 (5-k+1)..5。
    const std::vector<int>& lower_grid = first.first_line_centers;
    const int lower_count = std::min<int>(first.staff_lines, kCompleteStaffLines);
    if (static_cast<int>(lower_grid.size()) < 2 || lower_count < 2) {
        plan.reason = "lower first band has no usable staff line grid";
        return plan;
    }
    const int lower_first_number = kCompleteStaffLines - lower_count + 1;
    // ② 上帧末带输出之下的行里检测谱线：被丢掉的半条系统的 staff 上部（第 1..p 线）。
    const std::vector<int> upper_lines = line_centers(upper_gray, upper_out_y1, upper_height);
    if (upper_lines.empty()) {
        plan.reason = "no staff lines below upper last band";
        return plan;
    }
    const int upper_count = std::min<int>(static_cast<int>(upper_lines.size()),
                                          kCompleteStaffLines);
    std::vector<int> diffs;
    for (int number = std::max(1, lower_first_number); number <= upper_count; ++number) {
        const int grid_index = number - lower_first_number;
        if (grid_index < 0 || grid_index >= static_cast<int>(lower_grid.size())) {
            continue;
        }
        diffs.push_back(upper_lines[static_cast<std::size_t>(number - 1)] -
                        lower_grid[static_cast<std::size_t>(grid_index)]);
    }
    if (diffs.empty()) {
        plan.reason = "no common staff line number between frames";
        return plan;
    }
    std::sort(diffs.begin(), diffs.end());
    if (diffs.back() - diffs.front() > kMergeMaxLineResidual) {
        plan.reason = "staff line grid residual too large (spread=" +
                      std::to_string(diffs.back() - diffs.front()) + ")";
        return plan;
    }
    // ③ 线距一致：上帧缺失系统与下帧首带的 staff 线距中位数应基本相同。
    const double lower_spacing = median_spacing(lower_grid);
    const double upper_spacing = median_spacing(upper_lines);
    plan.deg = lower_spacing;
    if (lower_spacing <= 0.0 ||
        (upper_spacing > 0.0 && std::fabs(upper_spacing - lower_spacing) > kMergeDegTolerance)) {
        plan.reason = "staff line spacing mismatch (upper=" + std::to_string(upper_spacing) +
                      ", lower=" + std::to_string(lower_spacing) + ")";
        return plan;
    }
    // ④ 候选偏移 = 共同线号给出的 shift 去重；灰度 NCC 只在候选之间消歧（不搜索）。
    std::vector<int> candidates;
    for (const int diff : diffs) {
        if (std::find(candidates.begin(), candidates.end(), diff) == candidates.end()) {
            candidates.push_back(diff);
        }
    }
    const int verify_width = std::min(upper_image.width, lower_image.width);
    int shift = candidates.front();
    double best_ncc = -1.0;
    for (const int candidate : candidates) {
        const int overlap = upper_height - candidate;
        const int window = std::min(overlap, kVerifyGateRows);
        if (window < kMergeMinOverlapRows || candidate <= upper_out_y1) {
            continue;
        }
        const double score = region_ncc(upper_gray, candidate, lower_gray, 0, verify_width,
                                        window);
        if (score > best_ncc) {
            best_ncc = score;
            shift = candidate;
        }
    }
    const int overlap_rows = upper_height - shift;
    plan.overlap_rows = overlap_rows;
    if (shift <= upper_out_y1 || overlap_rows < kMergeMinOverlapRows) {
        plan.reason = "staff line grid offset does not overlap upper frame tail";
        return plan;
    }
    // ⑤ 线网格连续性：两侧线并集应正好补成 5 根等距 staff 线（残差/缺行都拒绝）。
    std::vector<int> combined;
    combined.reserve(upper_lines.size() + lower_grid.size());
    for (int index = 0; index < upper_count; ++index) {
        combined.push_back(upper_lines[static_cast<std::size_t>(index)]);
    }
    for (const int line : lower_grid) {
        combined.push_back(line + shift);
    }
    std::sort(combined.begin(), combined.end());
    std::vector<double> grid;
    for (const int line : combined) {
        if (!grid.empty() && static_cast<double>(line) - grid.back() <= 2.0) {
            grid.back() = (grid.back() + static_cast<double>(line)) / 2.0;
        } else {
            grid.push_back(static_cast<double>(line));
        }
    }
    if (static_cast<int>(grid.size()) != kCompleteStaffLines) {
        plan.reason = "merged staff grid does not have 5 lines (lines=" +
                      std::to_string(grid.size()) + ")";
        return plan;
    }
    for (std::size_t index = 1; index < grid.size(); ++index) {
        const double gap = grid[index] - grid[index - 1];
        if (gap < lower_spacing - 2.5 || gap > lower_spacing + 2.5) {
            plan.reason = "merged staff grid spacing inconsistent (gap=" +
                          std::to_string(gap) + ")";
            return plan;
        }
    }
    // ⑥ 号行补偿切点：下帧首带顶部被切掉半截号行，从 first_line 往上让出几行，
    // 用上帧的完整号行替换；上帧最多只能补到自己的帧底。
    int skip = first.first_line > 0 ? std::max(0, first.first_line - kMergeSplitTopPx) : 0;
    skip = std::min(skip, overlap_rows);
    int lower_out_y1 = std::min(lower_height, first.y1 + band_extra_bottom(lower_height));
    if (lower_bands.bands.size() > 1) {
        lower_out_y1 = std::min(lower_out_y1, lower_bands.bands[1].y0);
    }
    skip = std::min(skip, std::max(0, lower_out_y1 - 1));
    int split_row = shift + skip;   // 拼接点在上帧的行号（也是缺失带的下边界，不含）
    // 缺失带上边界：从拼接点向上找内容块顶；不越过上一条系统的带底（避免把 TAB 尾巴带进来）。
    int strip_top = find_content_top(upper_gray, last.y1, split_row);
    int strip_height = split_row - strip_top;
    if (strip_height < kMergeMinStripPx) {
        // 切点落在系统间空白里时退回按帧底拼接：缺失带 = 上帧 [内容块顶, 帧底)。
        skip = overlap_rows;
        split_row = upper_height;
        strip_top = find_content_top(upper_gray, last.y1, split_row);
        strip_height = split_row - strip_top;
    }
    if (strip_height < kMergeMinStripPx ||
        strip_height > static_cast<int>(std::lround(upper_height * kStripMaxFraction))) {
        plan.reason = "missing strip height out of range (height=" +
                      std::to_string(strip_height) + ")";
        return plan;
    }
    // ⑦ 结构校验：缺失带只该有号行与 1–2 根五线，拼接后 staff 线数达到完整值。
    const int strip_lines = count_line_rows(upper_gray, strip_top, strip_top + strip_height);
    const int staff_total = strip_lines + first.staff_lines;
    if (strip_lines > kStripMaxLines || staff_total != kCompleteStaffLines) {
        plan.reason = "row structure mismatch (strip_lines=" + std::to_string(strip_lines) +
                      ", staff_lines=" + std::to_string(first.staff_lines) + ")";
        return plan;
    }
    const int merged_height = strip_height + (lower_out_y1 - skip);
    const int reference_height = std::max(first.y1 - first.y0, last.y1 - last.y0);
    const double height_ratio =
        static_cast<double>(merged_height) / static_cast<double>(std::max(1, reference_height));
    if (height_ratio < kMergeMinHeightRatio || height_ratio > kMergeMaxHeightRatio) {
        plan.reason = "merged band height out of range (height=" +
                      std::to_string(merged_height) + ", reference=" +
                      std::to_string(reference_height) + ")";
        return plan;
    }
    // ⑧ 拼接点灰度 NCC：只作内容一致性下限与置信度次要项（对齐已由线网格给出）。
    const int verify_window = std::min(overlap_rows, std::max(kVerifyGateRows, skip + 12));
    const double pixel_ncc = region_ncc(upper_gray, shift, lower_gray, 0, verify_width,
                                        verify_window);
    plan.pixel_ncc = std::max(0.0, pixel_ncc);
    if (pixel_ncc < kMergePixelFloor) {
        plan.reason = "pixel content disagreement at grid offset (ncc=" +
                      std::to_string(pixel_ncc) + ")";
        return plan;
    }
    // 置信度 = 结构残差归一化（主）+ 灰度 NCC（次，权重低）；契约 §5.1 要求 <1.0。
    int line_residual = 0;
    for (const int diff : diffs) {
        line_residual = std::max(line_residual, std::abs(diff - shift));
    }
    plan.line_residual = line_residual;
    const double grid_confidence =
        1.0 - static_cast<double>(line_residual) / (2.0 * lower_spacing);
    if (grid_confidence < kMergeGridMinConfidence) {
        plan.reason = "line grid confidence below threshold (confidence=" +
                      std::to_string(grid_confidence) + ")";
        return plan;
    }
    const double confidence = (1.0 - kMergeNccWeight) * grid_confidence +
                              kMergeNccWeight * plan.pixel_ncc;
    plan.confidence = std::min(0.999, confidence);
    if (plan.confidence < kMergeMinConfidence) {
        plan.reason = "merge confidence below threshold (confidence=" +
                      std::to_string(plan.confidence) + ")";
        return plan;
    }
    plan.merged = true;
    plan.prefix_frame = static_cast<int>(upper_index);
    plan.prefix_y0 = strip_top;
    plan.prefix_y1 = split_row;
    plan.skip = skip;
    plan.lower_y1 = lower_out_y1;
    plan.clamp_upper_y1 = strip_top;
    return plan;
}

// ---- 行模式（row_mode）：先切出完整系统行、跨帧去重，再重新打包成页 ----
// 只输出“完整行”：staff 五线齐全且 TAB 块存在（容忍高亮压浅导致漏 1 根 TAB 弦）。
// 被帧顶/底切半的行暂不输出，只记 warning（下一步再做上下合并）。完整行在任意两帧重复
// 出现时按“行结构一致 + 匹配缩略 NCC”去重，保留更完整/更清晰的一版；输出行顺序按首次
// 出现的帧序，保证确定性（skeleton 会按印刷小节号重排）。

// 旧路径（按输入帧顺序拼接）定义在本文件后面；行模式检测不到完整行时回退到它。
StitchOutput stitch_systems_ordered(std::span<const common::Image> images,
                                    std::span<const Mask> masks, const PurifyOptions& options);

constexpr int kRowCompleteStaffLines = 5;
constexpr int kRowMinTabLines = 3;
// 去重判据（实测：同一行 ncc≈0.99、content≈0.95+、号行 NCC≈0.9+；不同行 content 多在
// 0.3–0.5，重复段落音乐能到 0.9 但号不同、号行 NCC 会掉下来）。
constexpr double kRowDupContentNcc = 0.90;
constexpr double kRowDupNumberNcc = 0.82;
constexpr double kRowDupClippedContentNcc = 0.93;
constexpr double kRowDupMaxDegDelta = 1.0;
constexpr double kRowDupMinHeightRatio = 0.85;
constexpr double kRowDupMaxHeightRatio = 1.20;

struct RowRef {
    std::size_t frame{0};
    std::size_t band{0};
};

int row_band_completeness(const SystemBand& band) {
    return std::min(band.staff_lines, kRowCompleteStaffLines) +
           std::min(band.tab_lines, kRowMinTabLines + 1);
}

// 匹配缩略图只压缩列、保留原始行数：谱线/音符是细横线，若按宽高等比例缩到 160 宽，
// 行数会掉到 20 多行，横线占满画面，不同小节行也会虚高到 0.9+。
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
double row_content_ncc(const GrayImage& upper, const SystemBand& upper_band,
                       const GrayImage& lower, const SystemBand& lower_band) {
    constexpr int kRowSampleCols = 160;
    constexpr int kSegmentRows = 24;
    if (upper.empty() || lower.empty()) {
        return -1.0;
    }
    const GrayImage a = column_sample(upper, kRowSampleCols);
    const GrayImage b = column_sample(lower, kRowSampleCols);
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

// 印刷号行（五线顶线以上的那条白边）的 NCC：同一行的号是同一个号，不同行的号不同，
// 用来排除“重复段落音乐几乎相同、只有号不同”的误判。号行被帧顶切掉时返回 -2。
double row_number_ncc(const GrayImage& upper, const SystemBand& upper_band,
                      const GrayImage& lower, const SystemBand& lower_band) {
    constexpr int kNumberStripRows = 36;
    // 带顶贴帧边 = 号行被切，带内 first_line 以上是残缺号行的下半截，不能当“号行”比。
    if (upper_band.y0 <= kMergeTopGluePx || lower_band.y0 <= kMergeTopGluePx) {
        return -2.0;
    }
    const int upper_strip = std::min(upper_band.first_line - upper_band.y0, kNumberStripRows);
    const int lower_strip = std::min(lower_band.first_line - lower_band.y0, kNumberStripRows);
    if (upper_strip < 8 || lower_strip < 8) {
        return -2.0;
    }
    const int rows = std::min({upper_strip, lower_strip, upper.height, lower.height});
    if (rows < 8) {
        return -2.0;
    }
    const GrayImage a = column_sample(upper, 160);
    const GrayImage b = column_sample(lower, 160);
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

bool band_is_complete_row(const SystemBand& band) {
    return band.staff_lines >= kRowCompleteStaffLines && band.tab_lines >= kRowMinTabLines;
}

// 同一行的行结构是否一致：staff 线数相等、TAB 弦数差 ≤1、五线线距接近、band 高接近。
bool row_structure_compatible(const SystemBand& a, const SystemBand& b) {
    if (a.staff_lines != b.staff_lines || std::abs(a.tab_lines - b.tab_lines) > 1) {
        return false;
    }
    const double spacing_a = median_spacing(a.first_line_centers);
    const double spacing_b = median_spacing(b.first_line_centers);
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

std::size_t find_root(std::vector<std::size_t>& parent, std::size_t index) {
    while (parent[index] != index) {
        parent[index] = parent[parent[index]];
        index = parent[index];
    }
    return index;
}

// 完整行去重：任意两帧的同内容完整行并成一组，每组只保留一版；返回按 (帧,带) 升序的
// 代表行。同帧内的带是不同小节行，所以一组里不能同时出现同一帧的两条带。
std::vector<RowRef> dedupe_complete_rows(const std::vector<FrameBands>& frames,
                                         const std::vector<RowRef>& rows,
                                         std::vector<PurifyWarning>& warnings) {
    std::vector<std::size_t> parent(rows.size());
    std::vector<std::vector<std::size_t>> group_frames(rows.size());
    for (std::size_t index = 0; index < parent.size(); ++index) {
        parent[index] = index;
        group_frames[index].push_back(rows[index].frame);
    }
    std::vector<double> best_content(rows.size(), -1.0);   // 与该组代表的内容匹配分（诊断用）
    for (std::size_t first = 0; first < rows.size(); ++first) {
        for (std::size_t second = first + 1; second < rows.size(); ++second) {
            const RowRef& a = rows[first];
            const RowRef& b = rows[second];
            if (a.frame == b.frame) {
                continue;
            }
            const FrameBands& frame_a = frames[a.frame];
            const FrameBands& frame_b = frames[b.frame];
            if (a.band >= frame_a.samples.size() || b.band >= frame_b.samples.size()) {
                continue;
            }
            if (!row_structure_compatible(frame_a.bands[a.band], frame_b.bands[b.band])) {
                continue;
            }
            const double content_ncc =
                row_content_ncc(frame_a.samples[a.band], frame_a.bands[a.band],
                                frame_b.samples[b.band], frame_b.bands[b.band]);
            const double number_ncc =
                row_number_ncc(frame_a.samples[a.band], frame_a.bands[a.band],
                               frame_b.samples[b.band], frame_b.bands[b.band]);
            bool duplicate = false;
            if (number_ncc < 0.0) {
                // 号行被帧顶切掉时没有号可比：只认内容几乎逐像素相同的一对（重复段落
                // 的音乐也能到 0.9 以上，所以这里阈值更严）。
                duplicate = content_ncc >= kRowDupClippedContentNcc;
            } else {
                duplicate = content_ncc >= kRowDupContentNcc && number_ncc >= kRowDupNumberNcc;
            }
            if (!duplicate) {
                continue;
            }
            const std::size_t root_a = find_root(parent, first);
            const std::size_t root_b = find_root(parent, second);
            if (root_a == root_b) {
                continue;
            }
            bool shared_frame = false;
            for (const std::size_t frame_x : group_frames[root_a]) {
                for (const std::size_t frame_y : group_frames[root_b]) {
                    if (frame_x == frame_y) {
                        shared_frame = true;
                        break;
                    }
                }
                if (shared_frame) {
                    break;
                }
            }
            if (shared_frame) {
                continue;
            }
            parent[root_b] = root_a;
            group_frames[root_a].insert(group_frames[root_a].end(), group_frames[root_b].begin(),
                                        group_frames[root_b].end());
            group_frames[root_b].clear();
            best_content[first] = std::max(best_content[first], content_ncc);
            best_content[second] = std::max(best_content[second], content_ncc);
        }
    }
    std::vector<std::vector<std::size_t>> groups(rows.size());
    for (std::size_t index = 0; index < rows.size(); ++index) {
        groups[find_root(parent, index)].push_back(index);
    }
    std::vector<RowRef> kept;
    kept.reserve(rows.size());
    for (std::size_t root = 0; root < groups.size(); ++root) {
        const std::vector<std::size_t>& group = groups[root];
        if (group.empty()) {
            continue;
        }
        std::size_t representative = group.front();
        for (const std::size_t member : group) {
            const SystemBand& candidate_band =
                frames[rows[member].frame].bands[rows[member].band];
            const SystemBand& best_band =
                frames[rows[representative].frame].bands[rows[representative].band];
            const int candidate_score = row_band_completeness(candidate_band);
            const int best_score = row_band_completeness(best_band);
            if (candidate_score != best_score) {
                if (candidate_score > best_score) {
                    representative = member;
                }
                continue;
            }
            const long candidate_ink = candidate_band.top_ink + candidate_band.bottom_ink;
            const long best_ink = best_band.top_ink + best_band.bottom_ink;
            if (candidate_ink != best_ink) {
                if (candidate_ink > best_ink) {
                    representative = member;
                }
                continue;
            }
            // 同等完整度下优先带顶没贴帧边的版本：贴边版本号行被切，骨架读不到印刷号。
            if (candidate_band.y0 != best_band.y0) {
                if (candidate_band.y0 > best_band.y0) {
                    representative = member;
                }
                continue;
            }
            const int candidate_height = candidate_band.y1 - candidate_band.y0;
            const int best_height = best_band.y1 - best_band.y0;
            if (candidate_height > best_height) {
                representative = member;
            }
        }
        for (const std::size_t member : group) {
            if (member == representative) {
                continue;
            }
            PurifyWarning warning;
            warning.code = "row_duplicate_dropped";
            warning.message = "row mode: frame " + std::to_string(rows[member].frame) + " band " +
                              std::to_string(rows[member].band) + " duplicate of frame " +
                              std::to_string(rows[representative].frame) + " band " +
                              std::to_string(rows[representative].band) + " (content_ncc=" +
                              std::to_string(best_content[member]) +
                              "); kept the more complete copy";
            warning.where = std::nullopt;
            warnings.push_back(std::move(warning));
        }
        kept.push_back(rows[representative]);
    }
    std::sort(kept.begin(), kept.end(), [](const RowRef& a, const RowRef& b) {
        if (a.frame != b.frame) {
            return a.frame < b.frame;
        }
        return a.band < b.band;
    });
    return kept;
}

// 行模式打包页的页级灰度阈值诊断：与 skeleton 的 adaptive_cut 同口径
// （p80 − 60，夹在 [60,200]），用来排查“行图里残留浅灰/黑条把整页阈值抬高”的问题。
double page_adaptive_cut(const common::Image& image) {
    const GrayImage gray = to_gray(image);
    if (gray.empty()) {
        return 128.0;
    }
    std::array<std::size_t, 256> histogram{};
    for (const uint8_t value : gray.pixels) {
        ++histogram[value];
    }
    const std::size_t target = static_cast<std::size_t>(
        static_cast<double>(gray.pixels.size()) * 0.8);
    std::size_t accumulated = 0;
    int p80 = 255;
    for (int value = 0; value < 256; ++value) {
        accumulated += histogram[static_cast<std::size_t>(value)];
        if (accumulated >= target) {
            p80 = value;
            break;
        }
    }
    return std::max(60.0, std::min(200.0, static_cast<double>(p80) - 60.0));
}

// 输入顺序可信检测（定义在本文件后面，依赖旧路径的 P2.5 合并计划）：行模式 summary 与
// 入口分派都要用它的结果。
struct OrderedInputCheck {
    int pairs{0};
    int matched{0};
    bool ordered{false};
};

OrderedInputCheck check_input_order(std::span<const common::Image> images, double min_overlap);

StitchOutput stitch_systems_rows(std::span<const common::Image> images,
                                 std::span<const Mask> masks, const PurifyOptions& options) {
    StitchOutput out;
    if (images.empty()) {
        return out;
    }
    std::vector<FrameBands> frames;
    frames.reserve(images.size());
    for (std::size_t index = 0; index < images.size(); ++index) {
        FrameBands bands = extract_bands_structured(images[index]);
        if (!bands.ok) {
            PurifyWarning warning;
            warning.code = "system_stitch_failed";
            warning.message =
                "row mode: video frame " + std::to_string(index) + " has no usable system bands";
            warning.where = std::nullopt;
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
    const int max_stitch_height = effective_max_side(options.max_side_px);

    std::vector<RowRef> complete_rows;
    std::size_t partial_total = 0;
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        std::string partials;
        const FrameBands& frame = frames[frame_index];
        for (std::size_t band_index = 0; band_index < frame.bands.size(); ++band_index) {
            const SystemBand& band = frame.bands[band_index];
            if (band_is_complete_row(band)) {
                complete_rows.push_back(RowRef{frame_index, band_index});
                continue;
            }
            ++partial_total;
            if (!partials.empty()) {
                partials += "; ";
            }
            partials += "y=[" + std::to_string(band.y0) + "," + std::to_string(band.y1) +
                        ") staff=" + std::to_string(band.staff_lines) +
                        " tab=" + std::to_string(band.tab_lines);
        }
        if (!partials.empty()) {
            PurifyWarning warning;
            warning.code = "row_partial_dropped";
            warning.message = "row mode: frame " + std::to_string(frame_index) +
                              " dropped partial row(s): " + partials;
            warning.where = std::nullopt;
            out.warnings.push_back(std::move(warning));
        }
    }
    if (complete_rows.empty()) {
        PurifyWarning warning;
        warning.code = "row_mode_fallback";
        warning.message =
            "row mode: no complete rows detected; falling back to ordered system stitching";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
        return stitch_systems_ordered(images, masks, options);
    }
    const std::vector<RowRef> rows = dedupe_complete_rows(frames, complete_rows, out.warnings);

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
    for (const RowRef& row : rows) {
        const FrameBands& frame = frames[row.frame];
        const SystemBand& band = frame.bands[row.band];
        const common::Image& source_image = images[row.frame];
        const int source_height = source_image.height;
        const int extra_top = band_extra_top(source_height);
        const int extra_bottom = band_extra_bottom(source_height);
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
        const int band_height = band_image.height;
        if (band_height <= 0) {
            continue;
        }
        Mask band_mask =
            row.frame < masks.size() ? crop_band_mask(masks[row.frame], crop_band, page_width)
                                     : make_mask(page_width, band_height);
        if (page.image.height > 0 &&
            page.image.height + kBandGapPx + band_height > max_stitch_height) {
            flush_page();
        }
        const bool first_on_page = page.image.height == 0;
        const int gap = first_on_page ? 0 : kBandGapPx;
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
        const int source = static_cast<int>(row.frame);
        if (page.sources.empty() || page.sources.back() != source) {
            page.sources.push_back(source);
        }
    }
    flush_page();
    std::string page_cuts;
    for (const StitchedPage& packed : out.pages) {
        if (!page_cuts.empty()) {
            page_cuts += ",";
        }
        page_cuts += std::to_string(static_cast<int>(std::lround(page_adaptive_cut(packed.image))));
    }
    const OrderedInputCheck order_check =
        check_input_order(images, effective_min_overlap(options.min_overlap));
    PurifyWarning summary;
    summary.code = "row_mode_packed";
    summary.message = "row mode: " + std::to_string(images.size()) + " frames -> " +
                      std::to_string(complete_rows.size()) + " complete rows (" +
                      std::to_string(partial_total) + " partial dropped, " +
                      std::to_string(complete_rows.size() - rows.size()) +
                      " duplicates dropped) -> " + std::to_string(rows.size()) +
                      " unique rows on " + std::to_string(out.pages.size()) +
                      " page(s); page adaptive cuts=" + page_cuts +
                      "; input order check=" + std::to_string(order_check.matched) + "/" +
                      std::to_string(order_check.pairs);
    summary.where = std::nullopt;
    out.warnings.push_back(std::move(summary));
    if (out.pages.empty()) {
        PurifyWarning warning;
        warning.code = "system_stitch_failed";
        warning.message = "row mode: system stitching produced no page";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
    }
    return out;
}

// 相邻帧“画面重叠”得分（与 order.cpp 的 order_score 同口径，但先做行投影粗搜）：
// 1) 行墨迹投影做 1D 互相关，取几个候选重叠行数；
// 2) 每个候选用列抽样（保留原始行分辨率）算 2D NCC，取最大。
// 直接对行数做 2D 全搜索太贵；行投影能把候选缩到几个，且不受“按宽高等比缩放会抹平
// 谱线/音符”的影响。视频截图按捕获顺序相邻时内容连续 → 分高；乱序/反向 → 分低。
// 该判据不依赖 V 系统带检测是否成功（da_shi_sui_xiong_kou 这类“帧顶切在 TAB”的截图 V 带会错配）。
double frame_pair_overlap_score(const GrayImage& upper_small, const GrayImage& lower_small,
                                double min_overlap) {
    if (upper_small.empty() || lower_small.empty()) {
        return -1.0;
    }
    const int width = std::min(upper_small.width, lower_small.width);
    if (width < 2) {
        return -1.0;
    }
    const int upper_height = upper_small.height;
    const int lower_height = lower_small.height;
    const int short_side = std::min(upper_height, lower_height);
    const int min_rows = std::max(
        2, static_cast<int>(std::lround(min_overlap * static_cast<double>(short_side))));
    const int max_rows = std::min(
        {upper_height - 1, lower_height - 1,
         static_cast<int>(std::lround(0.95 * static_cast<double>(lower_height)))});
    if (max_rows < min_rows) {
        return -1.0;
    }
    const auto row_profile = [width](const GrayImage& image) {
        std::vector<double> profile(static_cast<std::size_t>(image.height), 0.0);
        for (int y = 0; y < image.height; ++y) {
            int dark = 0;
            for (int x = 0; x < width; ++x) {
                dark += image.at(x, y) < 200 ? 1 : 0;
            }
            profile[static_cast<std::size_t>(y)] = static_cast<double>(dark);
        }
        return profile;
    };
    const std::vector<double> upper_profile = row_profile(upper_small);
    const std::vector<double> lower_profile = row_profile(lower_small);
    struct Candidate {
        int rows{0};
        double profile_score{0.0};
    };
    std::vector<Candidate> candidates;
    candidates.reserve(static_cast<std::size_t>(max_rows - min_rows + 1));
    for (int rows = min_rows; rows <= max_rows; ++rows) {
        double cross = 0.0;
        double upper_energy = 0.0;
        double lower_energy = 0.0;
        for (int offset = 0; offset < rows; ++offset) {
            const double upper_value =
                upper_profile[static_cast<std::size_t>(upper_height - rows + offset)];
            const double lower_value = lower_profile[static_cast<std::size_t>(offset)];
            cross += upper_value * lower_value;
            upper_energy += upper_value * upper_value;
            lower_energy += lower_value * lower_value;
        }
        if (upper_energy < 1e-6 || lower_energy < 1e-6) {
            continue;
        }
        candidates.push_back(
            Candidate{rows, cross / std::sqrt(upper_energy * lower_energy)});
    }
    if (candidates.empty()) {
        return -1.0;
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& first, const Candidate& second) {
                  return first.profile_score > second.profile_score;
              });
    double best = -2.0;
    constexpr int kMaxVerifyCandidates = 4;
    int verified = 0;
    std::vector<int> verified_rows;
    for (const Candidate& candidate : candidates) {
        // 相邻候选行数只差几行时只验一个，避免重复计算。
        bool near_existing = false;
        for (const int rows : verified_rows) {
            if (std::abs(rows - candidate.rows) <= 2) {
                near_existing = true;
                break;
            }
        }
        if (near_existing) {
            continue;
        }
        const double score =
            region_ncc(upper_small, upper_height - candidate.rows, lower_small, 0, width,
                       candidate.rows);
        best = std::max(best, score);
        verified_rows.push_back(candidate.rows);
        ++verified;
        if (verified >= kMaxVerifyCandidates) {
            break;
        }
    }
    return best;
}

// 输入顺序可信检测（row_mode 默认路径）：按原输入顺序看相邻帧能否可靠拼上——系统带有
// 重叠（overlap_band_count > 0）、V 带对不上但帧缝切在同一系统中间且线网格合并候选成立
// （P2.5 candidate），或者帧级画面重叠 NCC 达标（兜底，不依赖系统带检测）。
// 已有序的 V 截图（hanabi/stay/yuai）帧间系统连续，走旧顺序拼接路径，输出与行模式之前
// 逐字节一致；只有乱序/缺帧导致相邻对基本对不上时才进行模式。
OrderedInputCheck check_input_order(std::span<const common::Image> images, double min_overlap) {
    OrderedInputCheck check;
    const int count = static_cast<int>(images.size());
    if (count <= 1) {
        check.ordered = true;
        return check;
    }
    std::vector<FrameBands> frames;
    frames.reserve(images.size());
    std::vector<GrayImage> smalls;
    smalls.reserve(images.size());
    bool any_ok = false;
    for (const common::Image& image : images) {
        frames.push_back(extract_bands(image));
        any_ok = any_ok || frames.back().ok;
        smalls.push_back(column_sample(to_gray(image), 96));
    }
    if (!any_ok) {
        return check;
    }
    for (int index = 1; index < count; ++index) {
        ++check.pairs;
        const std::size_t upper_index = static_cast<std::size_t>(index - 1);
        const std::size_t lower_index = static_cast<std::size_t>(index);
        const FrameBands& upper = frames[upper_index];
        const FrameBands& lower = frames[lower_index];
        bool matched = upper.ok && lower.ok && overlap_band_count(upper, lower) > 0;
        if (!matched && upper.ok && lower.ok && !upper.bands.empty() && !lower.bands.empty()) {
            const FrameMerge plan = plan_frame_merge(images, frames, index - 1, index);
            matched = plan.candidate;
        }
        if (!matched) {
            const double overlap_score = frame_pair_overlap_score(
                smalls[upper_index], smalls[lower_index], min_overlap);
            matched = overlap_score >= kMinStitchScore;
        }
        check.matched += matched ? 1 : 0;
    }
    // 允许最多 2 处缺口（个别帧被裁/UI 遮挡/帧缝切半但 V 带对不上），其余相邻对必须可靠。
    constexpr int kAllowedGaps = 2;
    const int required = std::max(1, check.pairs - kAllowedGaps);
    check.ordered = check.matched >= required;
    return check;
}

StitchOutput stitch_systems_ordered(std::span<const common::Image> images,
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

    // 相邻系统带之间插入的空白行数（拼接输出）。
    struct BandRef {
        std::size_t frame{0};
        std::size_t band{0};
        // 该带贴帧顶被切（y0==0）时，小节号行在上一帧里还完整：把上一帧的号行贴回上方。
        int prepend_frame{-1};
        int prepend_y0{0};
        int prepend_y1{0};
        // P2.5 跨帧合并：把 prefix 帧 [prefix_y0, prefix_y1) 的像素补在本带上方，
        // 本帧从 skip 行开始取（跳过被切/偏亮的半截号行）。
        int merge_frame{-1};
        int merge_prefix_y0{0};
        int merge_prefix_y1{0};
        int merge_skip{0};
        double merge_confidence{0.0};
        std::vector<MergePart> merged_from;
        // 输出带下边界上限（-1=不夹）：上帧末带不能把下条系统的号行一起带走。
        int clamp_y1{-1};

        bool merging() const { return merge_frame >= 0; }
    };

    // 输出一条系统带；带顶/带底留白与相邻带夹取的规则对单帧、去重、合并三种来源一致。
    const auto append_band = [&](const BandRef& ref, const FrameBands& frame) {
        const SystemBand& band = frame.bands[ref.band];
        const int source = static_cast<int>(ref.frame);
        const common::Image& source_image = images[static_cast<std::size_t>(source)];
        const int source_height = source_image.height;
        // 输出时给系统带留足白边：检测带本身很窄，这里额外扩上 6%/下 5% 页高；
        // 只在同一帧内与相邻 band 的边界夹住，避免重叠；首/尾带直接用页面边界。
        const int extra_top = band_extra_top(source_height);
        const int extra_bottom = band_extra_bottom(source_height);
        int out_y0 = std::max(0, band.y0 - extra_top);
        // 号行从上一帧补回时，本帧顶部那几行是被切掉一半的字（会和补回的号重叠），跳过。
        if (ref.prepend_frame >= 0 && band.first_line > 0) {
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
        SystemBand crop_band;
        crop_band.y0 = ref.merging() ? std::max(0, ref.merge_skip) : out_y0;
        crop_band.y1 = out_y1;
        int band_height = crop_band.y1 - crop_band.y0;
        if (band_height <= 0) {
            return;
        }
        common::Image band_image =
            crop_band_image(source_image, crop_band, page_width);
        Mask band_mask =
            static_cast<std::size_t>(source) < masks.size()
                ? crop_band_mask(masks[static_cast<std::size_t>(source)], crop_band, page_width)
                : make_mask(page_width, band_height);
        // 小节号行被帧顶切掉时，用上一帧同一系统带的号行补在上面。
        const bool has_prepend = ref.prepend_frame >= 0 && ref.prepend_y1 > ref.prepend_y0 &&
                                 static_cast<std::size_t>(ref.prepend_frame) < images.size();
        bool has_merged_mask = false;
        Mask merged_band_mask;
        if (has_prepend) {
            SystemBand strip_band;
            strip_band.y0 = ref.prepend_y0;
            strip_band.y1 = ref.prepend_y1;
            const common::Image strip = crop_band_image(
                images[static_cast<std::size_t>(ref.prepend_frame)], strip_band, page_width);
            common::Image combined;
            combined.width = page_width;
            combined.height = strip.height + band_image.height;
            combined.channels = 3;
            combined.pixels.assign(combined.byte_size(), 255);
            for (int y = 0; y < strip.height; ++y) {
                std::copy(strip.row(y), strip.row(y) + page_width * 3, combined.row(y));
            }
            for (int y = 0; y < band_image.height; ++y) {
                std::copy(band_image.row(y), band_image.row(y) + page_width * 3,
                          combined.row(strip.height + y));
            }
            band_image = std::move(combined);
            band_height = band_image.height;
        } else if (ref.merging() &&
                   static_cast<std::size_t>(ref.merge_frame) < images.size()) {
            // P2.5：上帧缺失带（号行 + 系统上部线块）+ 下帧首带下半部分 = 一条完整系统。
            SystemBand prefix_band;
            prefix_band.y0 = ref.merge_prefix_y0;
            prefix_band.y1 = ref.merge_prefix_y1;
            const int prefix_height = prefix_band.y1 - prefix_band.y0;
            if (prefix_height <= 0) {
                return;
            }
            const common::Image prefix = crop_band_image(
                images[static_cast<std::size_t>(ref.merge_frame)], prefix_band, page_width);
            Mask prefix_mask =
                static_cast<std::size_t>(ref.merge_frame) < masks.size()
                    ? crop_band_mask(masks[static_cast<std::size_t>(ref.merge_frame)],
                                     prefix_band, page_width)
                    : make_mask(page_width, prefix_height);
            common::Image combined;
            combined.width = page_width;
            combined.height = prefix_height + band_image.height;
            combined.channels = 3;
            combined.pixels.assign(combined.byte_size(), 255);
            for (int y = 0; y < prefix.height; ++y) {
                std::copy(prefix.row(y), prefix.row(y) + page_width * 3, combined.row(y));
            }
            for (int y = 0; y < band_image.height; ++y) {
                std::copy(band_image.row(y), band_image.row(y) + page_width * 3,
                          combined.row(prefix_height + y));
            }
            band_image = std::move(combined);
            band_height = band_image.height;
            merged_band_mask = make_mask(page_width, band_height);
            for (int y = 0; y < prefix_mask.height && y < band_height; ++y) {
                std::copy(prefix_mask.bits.data() + prefix_mask.index(0, y),
                          prefix_mask.bits.data() + prefix_mask.index(0, y) + page_width,
                          merged_band_mask.bits.data() + merged_band_mask.index(0, y));
            }
            for (int y = 0; y < band_mask.height && prefix_height + y < band_height; ++y) {
                std::copy(band_mask.bits.data() + band_mask.index(0, y),
                          band_mask.bits.data() + band_mask.index(0, y) + page_width,
                          merged_band_mask.bits.data() +
                              merged_band_mask.index(0, prefix_height + y));
            }
            has_merged_mask = true;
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
        for (int y = 0; y < band_height; ++y) {
            std::copy(band_image.row(y), band_image.row(y) + page_width * 3,
                      merged.row(old_height + gap + y));
        }
        Mask page_band_mask = has_merged_mask ? std::move(merged_band_mask) : std::move(band_mask);
        Mask merged_mask = make_mask(page_width, new_height);
        for (int y = 0; y < old_height && y < page.mask.height; ++y) {
            std::copy(page.mask.bits.data() + page.mask.index(0, y),
                      page.mask.bits.data() + page.mask.index(0, y) + page_width,
                      merged_mask.bits.data() + merged_mask.index(0, y));
        }
        for (int y = 0; y < band_height && y < page_band_mask.height; ++y) {
            std::copy(page_band_mask.bits.data() + page_band_mask.index(0, y),
                      page_band_mask.bits.data() + page_band_mask.index(0, y) + page_width,
                      merged_mask.bits.data() + merged_mask.index(0, old_height + gap + y));
        }
        page.image = std::move(merged);
        page.mask = std::move(merged_mask);
        if (page.sources.empty() || page.sources.back() != source) {
            page.sources.push_back(source);
        }
        // P2.5 provenance：只记合并出来的带，band 用最终落位后的页坐标。
        if (ref.merging()) {
            SystemOrigin origin;
            origin.band = common::Rect{0, old_height + gap, page_width, band_height};
            origin.merged_from = ref.merged_from;
            origin.merge_confidence = ref.merge_confidence;
            page.system_origins.push_back(std::move(origin));
        }
    };

    // 先把所有帧的系统带排成一条输出序列，再做重叠去重与选帧。
    // 必须延迟输出：重叠带的完整版本可能在下一帧，要等两帧都检测完才能选；
    // 序列里的条目在下一帧出现同内容版本且更完整时会被替换（内容只保留一份）。
    std::vector<BandRef> sequence;
    const auto append_frame_bands = [&sequence, &frames](std::size_t frame,
                                                         std::size_t first_band) {
        for (std::size_t band_index = first_band; band_index < frames[frame].bands.size();
             ++band_index) {
            sequence.push_back(BandRef{});
            sequence.back().frame = frame;
            sequence.back().band = band_index;
        }
    };

    append_frame_bands(0, 0);
    for (std::size_t frame_index = 1; frame_index < frames.size(); ++frame_index) {
        const int overlap = overlap_band_count(frames[frame_index - 1], frames[frame_index]);
        FrameMerge merge;
        if (overlap == 0) {
            PurifyWarning warning;
            warning.code = "stitched_without_overlap";
            warning.message = "system bands: no overlap between frame " +
                              std::to_string(frame_index - 1) + " and " +
                              std::to_string(frame_index) + "; concatenated in input order";
            warning.where = std::nullopt;
            out.warnings.push_back(std::move(warning));
            // P2.5：系统带对不上但帧缝可能切在同一系统中间，尝试跨帧补齐缺失带。
            if (options.detect_systems) {
                merge = plan_frame_merge(images, frames, frame_index - 1, frame_index);
                if (merge.merged) {
                    for (auto ref = sequence.rbegin(); ref != sequence.rend(); ++ref) {
                        if (ref->frame != frame_index - 1 ||
                            ref->band + 1 != frames[frame_index - 1].bands.size()) {
                            continue;
                        }
                        ref->clamp_y1 = merge.clamp_upper_y1;
                        break;
                    }
                    PurifyWarning merged_warning;
                    merged_warning.code = "system_merged_across_frames";
                    merged_warning.message =
                        "system bands: frame " + std::to_string(frame_index - 1) +
                        " missing strip [" + std::to_string(merge.prefix_y0) + "," +
                        std::to_string(merge.prefix_y1) + ") + frame " +
                        std::to_string(frame_index) + " first band from row " +
                        std::to_string(merge.skip) + " merged across frame seam (overlap=" +
                        std::to_string(merge.overlap_rows) + ", residual=" +
                        std::to_string(merge.line_residual) + "px, deg=" +
                        std::to_string(merge.deg) + ", ncc=" +
                        std::to_string(merge.pixel_ncc) + ", confidence=" +
                        std::to_string(merge.confidence) + ")";
                    merged_warning.where = std::nullopt;
                    out.warnings.push_back(std::move(merged_warning));
                } else if (merge.candidate) {
                    PurifyWarning uncertain;
                    uncertain.code = "system_merge_uncertain";
                    uncertain.message =
                        "system bands: frame " + std::to_string(frame_index - 1) +
                        "/" + std::to_string(frame_index) +
                        " seam may cut a system but merge was not applied (" + merge.reason +
                        "); kept separate bands";
                    uncertain.where = std::nullopt;
                    out.warnings.push_back(std::move(uncertain));
                }
            }
        }
        const std::size_t overlap_count = static_cast<std::size_t>(overlap);
        const std::size_t previous_bands = frames[frame_index - 1].bands.size();
        for (std::size_t pair = 0; pair < overlap_count; ++pair) {
            const std::size_t upper_band = previous_bands - overlap_count + pair;
            for (auto ref = sequence.rbegin(); ref != sequence.rend(); ++ref) {
                if (ref->frame != frame_index - 1 || ref->band != upper_band) {
                    continue;
                }
                const SystemBand& upper_band_data = frames[frame_index - 1].bands[upper_band];
                const SystemBand& lower_band_data = frames[frame_index].bands[pair];
                const bool lower_preferred = lower_band_preferred(upper_band_data, lower_band_data);
                if (lower_preferred) {
                    ref->frame = frame_index;
                    ref->band = pair;
                    // 版本被替换后，之前挂的跨帧合并证据不再成立。
                    ref->merge_frame = -1;
                    ref->merge_confidence = 0.0;
                    ref->merged_from.clear();
                }
                if (options.detect_systems) {
                    PurifyWarning duplicate;
                    duplicate.code = "system_duplicate_dropped";
                    duplicate.message =
                        "system bands: frame " + std::to_string(frame_index - 1) + " band " +
                        std::to_string(upper_band) + " and frame " +
                        std::to_string(frame_index) + " band " + std::to_string(pair) +
                        " are duplicates; kept frame " +
                        std::to_string(lower_preferred ? frame_index : frame_index - 1) + " band " +
                        std::to_string(lower_preferred ? pair : upper_band);
                    duplicate.where = std::nullopt;
                    out.warnings.push_back(std::move(duplicate));
                }
                // 下一帧的首带贴帧顶被切（y0 很小）而上一帧同一条带完整：把上一帧的
                // 小节号行补回（实测 yuai 69-72 的号就是被帧顶切掉、读成 0 的）。
                if (lower_band_data.y0 <= 4 && upper_band_data.y0 > 4 &&
                    upper_band_data.y1 > upper_band_data.y0) {
                    // 只取带顶上方的号行，别把上一条系统的 TAB 尾巴也带上（会干扰带检测）。
                    const int strip_top = std::min(upper_band_data.y0 + 4, upper_band_data.y1);
                    const int strip_bottom = std::min(upper_band_data.y0 + 30, upper_band_data.y1);
                    if (strip_bottom - strip_top >= 8) {
                        ref->prepend_frame = static_cast<int>(frame_index - 1);
                        ref->prepend_y0 = strip_top;
                        ref->prepend_y1 = strip_bottom;
                    }
                }
                break;
            }
        }
        const std::size_t first_new_ref = sequence.size();
        append_frame_bands(frame_index, overlap_count);
        if (merge.merged && overlap_count == 0 && sequence.size() > first_new_ref) {
            BandRef& ref = sequence[first_new_ref];
            ref.merge_frame = merge.prefix_frame;
            ref.merge_prefix_y0 = merge.prefix_y0;
            ref.merge_prefix_y1 = merge.prefix_y1;
            ref.merge_skip = merge.skip;
            ref.merge_confidence = merge.confidence;
            ref.merged_from.push_back(
                MergePart{merge.prefix_frame, merge.prefix_y0, merge.prefix_y1});
            ref.merged_from.push_back(
                MergePart{static_cast<int>(frame_index), merge.skip, merge.lower_y1});
        }
    }
    for (const BandRef& ref : sequence) {
        append_band(ref, frames[ref.frame]);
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

}  // namespace

StitchOutput stitch_systems(std::span<const common::Image> images,
                            std::span<const Mask> masks, const PurifyOptions& options) {
    // 行模式只用于 V 系统带拼接（P/S 不走这里）；row_mode=false 保持旧的“按输入帧顺序”行为。
    if (!options.row_mode) {
        return stitch_systems_ordered(images, masks, options);
    }
    if (!options.row_mode_force) {
        // 默认先确认输入顺序是否可信：已有序 V 单元走旧路径，避免行模式重排页/改行图。
        const OrderedInputCheck check =
            check_input_order(images, effective_min_overlap(options.min_overlap));
        if (check.ordered) {
            StitchOutput ordered = stitch_systems_ordered(images, masks, options);
            PurifyWarning warning;
            warning.code = "row_mode_skipped_ordered_input";
            warning.message =
                "row mode skipped: input order looks reliable (" +
                std::to_string(check.matched) + "/" + std::to_string(check.pairs) +
                " adjacent frame pairs overlap or merge); used ordered stitch path";
            warning.where = std::nullopt;
            ordered.warnings.push_back(std::move(warning));
            return ordered;
        }
    }
    return stitch_systems_rows(images, masks, options);
}

}  // namespace aiaomr::purify::detail
