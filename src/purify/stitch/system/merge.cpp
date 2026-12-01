#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../overlap.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {
namespace {

// ---- P2.5 跨帧“同一条小节”的合并 ----
// 帧缝切在同一条系统中间时：上一帧底部只剩 1–2 根五线，带检测把它丢掉；下一帧首带贴
// 帧顶、号行被切。两帧系统带因此对不上（overlap_band_count==0），但内容仍在同一条系统的
// 上半/下半。对齐不用像素 NCC 搜索（重叠带小、行内容稀疏时相关峰平坦），改用**线网格**：
// 上帧末带之下检测到的 staff 线是第 1..p 线，下帧首带检出的 staff 线是被帧顶切剩的第
// (5−k+1)..5 线；两边共同线号的 u_i − l_i 就是帧偏移，残差 ≤2px 才认。灰度 NCC 只用来
// 在几个候选偏移里消歧、并作为置信度的次要项。
// 合并 = 上帧 [缺失带顶, 帧高−O+skip)（号行 + 系统上部线块）+ 下帧首带 [skip, out_y1)。
// 只按输入顺序合并，线网格/结构对不上就保留两条独立带（宁可重复，也不丢小节）。
constexpr double kMergeMinConfidence = 0.80; // 合并置信度下限（契约 §5.1 初值）
// 以下像素余量全部按线距/带高缩放，不再写死 px。
constexpr int kStripMaxLines = 2;            // 缺失带最多含的线行数（再多说明吞进了整条系统）
constexpr int kCompleteStaffLines = 5;       // 合并后 staff 线数目标（契约 §5.1）
constexpr double kStripMaxFraction = 0.35;   // 缺失带高占上帧高的上限
constexpr double kMergeMinHeightRatio = 0.9; // 合并带高 / 参考带高 的合理区间
constexpr double kMergeMaxHeightRatio = 1.9;
constexpr double kMergeDegTolerance = 1.0;       // 两侧线距中位数容差（整数取整会抖 0.5px）
constexpr double kMergeGridMinConfidence = 0.80; // 线网格残差归一化后的置信度下限
constexpr double kMergePixelFloor = 0.60;        // 灰度 NCC 只作内容一致性下限（不作对齐）
constexpr double kMergeNccWeight = 0.25;         // NCC 在置信度里的权重（结构为主）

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

// 按线距缩放像素余量；spacing<=0 时用带高 2% 兜底。
int spacing_px(double spacing, int band_height, double ratio, int floor_px) {
    if (spacing <= 0.0) {
        spacing = std::max(1.0, band_height * 0.02);
    }
    return std::max(floor_px, static_cast<int>(std::lround(spacing * ratio)));
}

// 对齐阶段产物：上下帧灰度 + 线网格给出的拼接偏移，以及结构/灰度校验需要的证据。
struct MergeAlignment {
    GrayImage upper_gray;
    GrayImage lower_gray;
    const SystemBand* last{nullptr};
    const SystemBand* first{nullptr};
    const FrameBands* lower_bands{nullptr};
    std::size_t upper_index{0};
    int upper_height{0};
    int lower_height{0};
    int upper_out_y1{0};
    int verify_width{0};
    int shift{0};
    int overlap_rows{0};
    double lower_spacing{0.0};
    std::vector<int> diffs;
};

// 阶段 1–5：候选判定、线网格对齐、拼接偏移选择；返回 false 时 plan->reason 已填。
bool align_frame_merge(std::span<const common::Image> images, const std::vector<FrameBands>& frames,
                       std::size_t upper_index, std::size_t lower_index, FrameMerge* plan,
                       MergeAlignment* alignment) {
    const FrameBands& upper_bands = frames[upper_index];
    const FrameBands& lower_bands = frames[lower_index];
    if (upper_bands.bands.empty() || lower_bands.bands.empty()) {
        return false;
    }
    const SystemBand& last = upper_bands.bands.back();
    const SystemBand& first = lower_bands.bands.front();
    const common::Image& upper_image = images[upper_index];
    const common::Image& lower_image = images[lower_index];
    const int upper_height = upper_image.height;
    const int lower_height = lower_image.height;
    double spacing = median_spacing(first.first_line_centers);
    if (spacing <= 0.0) {
        spacing = median_spacing(last.first_line_centers);
    }
    const int top_glue_px = spacing_px(spacing, first.y1 - first.y0, 0.3, 3);
    const int tail_min_px = spacing_px(spacing, last.y1 - last.y0, 0.3, 4);
    // 候选：下帧首带贴帧顶（号行被切），且上帧末带输出之后还有内容尾巴。
    if (first.y0 > top_glue_px) {
        return false;
    }
    const int upper_out_y1 = std::min(upper_height, last.y1 + band_extra_bottom(upper_height, spacing));
    if (upper_out_y1 >= upper_height - tail_min_px) {
        return false;
    }
    plan->candidate = true;
    alignment->last = &last;
    alignment->first = &first;
    alignment->lower_bands = &lower_bands;
    alignment->upper_index = upper_index;
    alignment->upper_height = upper_height;
    alignment->lower_height = lower_height;
    alignment->upper_out_y1 = upper_out_y1;
    alignment->upper_gray = to_gray(upper_image);
    alignment->lower_gray = to_gray(lower_image);
    const GrayImage& upper_gray = alignment->upper_gray;
    const GrayImage& lower_gray = alignment->lower_gray;
    // ① 线网格：下帧首带检出的 staff 线是帧顶切剩的下面 k 根，编号 (5-k+1)..5。
    const std::vector<int>& lower_grid = first.first_line_centers;
    const int lower_count = std::min<int>(first.staff_lines, kCompleteStaffLines);
    if (static_cast<int>(lower_grid.size()) < 2 || lower_count < 2) {
        plan->reason = "lower first band has no usable staff line grid";
        return false;
    }
    const int lower_first_number = kCompleteStaffLines - lower_count + 1;
    // ② 上帧末带输出之下的行里检测谱线：被丢掉的半条系统的 staff 上部（第 1..p 线）。
    const std::vector<int> upper_lines = line_centers(upper_gray, upper_out_y1, upper_height);
    if (upper_lines.empty()) {
        plan->reason = "no staff lines below upper last band";
        return false;
    }
    const int upper_count =
        std::min<int>(static_cast<int>(upper_lines.size()), kCompleteStaffLines);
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
        plan->reason = "no common staff line number between frames";
        return false;
    }
    std::sort(diffs.begin(), diffs.end());
    const double lower_spacing = median_spacing(lower_grid);
    const int max_residual = std::max(1, static_cast<int>(std::lround(lower_spacing * 0.15)));
    if (diffs.back() - diffs.front() > max_residual) {
        plan->reason = "staff line grid residual too large (spread=" +
                       std::to_string(diffs.back() - diffs.front()) + ")";
        return false;
    }
    // ③ 线距一致：上帧缺失系统与下帧首带的 staff 线距中位数应基本相同。
    const double upper_spacing = median_spacing(upper_lines);
    plan->deg = lower_spacing;
    if (lower_spacing <= 0.0 ||
        (upper_spacing > 0.0 && std::fabs(upper_spacing - lower_spacing) > kMergeDegTolerance)) {
        plan->reason = "staff line spacing mismatch (upper=" + std::to_string(upper_spacing) +
                       ", lower=" + std::to_string(lower_spacing) + ")";
        return false;
    }
    // ④ 候选偏移 = 共同线号给出的 shift 去重；灰度 NCC 只在候选之间消歧（不搜索）。
    std::vector<int> candidates;
    for (const int diff : diffs) {
        if (std::find(candidates.begin(), candidates.end(), diff) == candidates.end()) {
            candidates.push_back(diff);
        }
    }
    const int verify_width = std::min(upper_image.width, lower_image.width);
    const int min_overlap_rows =
        std::max(4, static_cast<int>(std::lround(lower_spacing * 0.6)));
    const int verify_gate_rows =
        std::max(16, static_cast<int>(std::lround(lower_spacing * 3.0)));
    int shift = candidates.front();
    double best_ncc = -1.0;
    for (const int candidate : candidates) {
        const int overlap = upper_height - candidate;
        const int window = std::min(overlap, verify_gate_rows);
        if (window < min_overlap_rows || candidate <= upper_out_y1) {
            continue;
        }
        const double score = region_ncc(upper_gray, candidate, lower_gray, 0, verify_width, window);
        if (score > best_ncc) {
            best_ncc = score;
            shift = candidate;
        }
    }
    const int overlap_rows = upper_height - shift;
    plan->overlap_rows = overlap_rows;
    if (shift <= upper_out_y1 || overlap_rows < min_overlap_rows) {
        plan->reason = "staff line grid offset does not overlap upper frame tail";
        return false;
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
        plan->reason =
            "merged staff grid does not have 5 lines (lines=" + std::to_string(grid.size()) + ")";
        return false;
    }
    for (std::size_t index = 1; index < grid.size(); ++index) {
        const double gap = grid[index] - grid[index - 1];
        if (gap < lower_spacing - 2.5 || gap > lower_spacing + 2.5) {
            plan->reason =
                "merged staff grid spacing inconsistent (gap=" + std::to_string(gap) + ")";
            return false;
        }
    }
    alignment->verify_width = verify_width;
    alignment->shift = shift;
    alignment->overlap_rows = overlap_rows;
    alignment->lower_spacing = lower_spacing;
    alignment->diffs = std::move(diffs);
    return true;
}

// 阶段 6–8：号行补偿切点、缺失带结构/高度/灰度校验与置信度；失败时填 plan->reason。
void finalize_frame_merge(FrameMerge* plan, const MergeAlignment& alignment) {
    const GrayImage& upper_gray = alignment.upper_gray;
    const SystemBand& last = *alignment.last;
    const SystemBand& first = *alignment.first;
    const FrameBands& lower_bands = *alignment.lower_bands;
    const int upper_height = alignment.upper_height;
    const int lower_height = alignment.lower_height;
    const int overlap_rows = alignment.overlap_rows;
    const int shift = alignment.shift;
    const int verify_width = alignment.verify_width;
    const double lower_spacing = alignment.lower_spacing;
    const int split_top_px = spacing_px(lower_spacing, first.y1 - first.y0, 0.3, 2);
    const int min_strip_px = spacing_px(lower_spacing, first.y1 - first.y0, 0.2, 2);
    // ⑥ 号行补偿切点：下帧首带顶部被切掉半截号行，从 first_line 往上让出几行，
    // 用上帧的完整号行替换；上帧最多只能补到自己的帧底。
    int skip = first.first_line > 0 ? std::max(0, first.first_line - split_top_px) : 0;
    skip = std::min(skip, overlap_rows);
    int lower_out_y1 = std::min(lower_height, first.y1 + band_extra_bottom(lower_height, lower_spacing));
    if (lower_bands.bands.size() > 1) {
        lower_out_y1 = std::min(lower_out_y1, lower_bands.bands[1].y0);
    }
    skip = std::min(skip, std::max(0, lower_out_y1 - 1));
    int split_row = shift + skip; // 拼接点在上帧的行号（也是缺失带的下边界，不含）
    // 缺失带上边界：从拼接点向上找内容块顶；不越过上一条系统的带底（避免把 TAB 尾巴带进来）。
    int strip_top = find_content_top(upper_gray, last.y1, split_row);
    int strip_height = split_row - strip_top;
    if (strip_height < min_strip_px) {
        // 切点落在系统间空白里时退回按帧底拼接：缺失带 = 上帧 [内容块顶, 帧底)。
        skip = overlap_rows;
        split_row = upper_height;
        strip_top = find_content_top(upper_gray, last.y1, split_row);
        strip_height = split_row - strip_top;
    }
    if (strip_height < min_strip_px ||
        strip_height > static_cast<int>(std::lround(upper_height * kStripMaxFraction))) {
        plan->reason =
            "missing strip height out of range (height=" + std::to_string(strip_height) + ")";
        return;
    }
    // ⑦ 结构校验：缺失带只该有号行与 1–2 根五线，拼接后 staff 线数达到完整值。
    const int strip_lines = count_line_rows(upper_gray, strip_top, strip_top + strip_height);
    const int staff_total = strip_lines + first.staff_lines;
    if (strip_lines > kStripMaxLines || staff_total != kCompleteStaffLines) {
        plan->reason = "row structure mismatch (strip_lines=" + std::to_string(strip_lines) +
                       ", staff_lines=" + std::to_string(first.staff_lines) + ")";
        return;
    }
    const int merged_height = strip_height + (lower_out_y1 - skip);
    const int reference_height = std::max(first.y1 - first.y0, last.y1 - last.y0);
    const double height_ratio =
        static_cast<double>(merged_height) / static_cast<double>(std::max(1, reference_height));
    if (height_ratio < kMergeMinHeightRatio || height_ratio > kMergeMaxHeightRatio) {
        plan->reason = "merged band height out of range (height=" + std::to_string(merged_height) +
                       ", reference=" + std::to_string(reference_height) + ")";
        return;
    }
    // ⑧ 拼接点灰度 NCC：只作内容一致性下限与置信度次要项（对齐已由线网格给出）。
    const int verify_gate_rows =
        std::max(16, static_cast<int>(std::lround(lower_spacing * 3.0)));
    const int verify_window =
        std::min(overlap_rows, std::max(verify_gate_rows, skip + 12));
    const double pixel_ncc =
        region_ncc(upper_gray, shift, alignment.lower_gray, 0, verify_width, verify_window);
    plan->pixel_ncc = std::max(0.0, pixel_ncc);
    if (pixel_ncc < kMergePixelFloor) {
        plan->reason =
            "pixel content disagreement at grid offset (ncc=" + std::to_string(pixel_ncc) + ")";
        return;
    }
    // 置信度 = 结构残差归一化（主）+ 灰度 NCC（次，权重低）；契约 §5.1 要求 <1.0。
    int line_residual = 0;
    for (const int diff : alignment.diffs) {
        line_residual = std::max(line_residual, std::abs(diff - shift));
    }
    plan->line_residual = line_residual;
    const double grid_confidence = 1.0 - static_cast<double>(line_residual) / (2.0 * lower_spacing);
    if (grid_confidence < kMergeGridMinConfidence) {
        plan->reason =
            "line grid confidence below threshold (confidence=" + std::to_string(grid_confidence) +
            ")";
        return;
    }
    const double confidence =
        (1.0 - kMergeNccWeight) * grid_confidence + kMergeNccWeight * plan->pixel_ncc;
    plan->confidence = std::min(0.999, confidence);
    if (plan->confidence < kMergeMinConfidence) {
        plan->reason =
            "merge confidence below threshold (confidence=" + std::to_string(plan->confidence) +
            ")";
        return;
    }
    plan->merged = true;
    plan->prefix_frame = static_cast<int>(alignment.upper_index);
    plan->prefix_y0 = strip_top;
    plan->prefix_y1 = split_row;
    plan->skip = skip;
    plan->lower_y1 = lower_out_y1;
    plan->clamp_upper_y1 = strip_top;
}

} // namespace

FrameMerge plan_frame_merge(std::span<const common::Image> images,
                            const std::vector<FrameBands>& frames, std::size_t upper_index,
                            std::size_t lower_index) {
    FrameMerge plan;
    MergeAlignment alignment;
    if (!align_frame_merge(images, frames, upper_index, lower_index, &plan, &alignment)) {
        return plan;
    }
    finalize_frame_merge(&plan, alignment);
    return plan;
}

// 旧路径的 P2.5 半系统合并候选判定；行模式的“输入顺序可信”检测复用同一判据。
bool has_frame_merge_candidate(std::span<const common::Image> images,
                               const std::vector<FrameBands>& frames, std::size_t upper_index,
                               std::size_t lower_index) {
    return plan_frame_merge(images, frames, upper_index, lower_index).candidate;
}

} // namespace aiaomr::purify::detail
