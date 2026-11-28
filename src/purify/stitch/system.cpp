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

// ---- 行模式（row_mode）：切出系统行（完整行 + 跨帧 partial 上下合并），去重后打包成页 ----
// 只输出“完整行”：staff 五线齐全且 TAB 块存在（容忍高亮压浅导致漏 1 根 TAB 弦）。被帧顶/
// 底切半的行先作为 partial 收集：按行布局先验（staff1→tab1 距离、TAB 弦距）把“上帧 staff
// 半行 + 下帧 TAB 半行”跨帧配对，再用竖线（小节线）x 对齐校验，能补成完整行的合并输出
// （row_partial_merged），否则丢弃并记 row_partial_dropped。完整行与合并行一起做内容去重；
// 输出行顺序按首次出现的帧序，保证确定性（skeleton 会按印刷小节号重排）。
// 旧路径（按输入帧顺序拼接）定义在本文件后面；行模式/入口分派都要回退或对比它。
StitchOutput stitch_systems_ordered(std::span<const common::Image> images,
                                    std::span<const Mask> masks, const PurifyOptions& options,
                                    int* row_count = nullptr);

StitchOutput stitch_systems_rows(std::span<const common::Image> images,
                                 std::span<const Mask> masks, const PurifyOptions& options,
                                 int* row_count = nullptr);

double frame_pair_overlap_score(const GrayImage& upper_small, const GrayImage& lower_small,
                                double min_overlap);

// 乱序输入的行模式帧序估计：按帧级画面重叠得分贪心串成一条链（同 order.cpp 的思路），
// 只用于把“帧底切半行”和“下一帧帧顶切半行”配对，不改变行输出顺序。
std::vector<int> estimate_frame_order(std::span<const common::Image> images, double min_overlap);

constexpr int kRowCompleteStaffLines = 5;
constexpr int kRowMinTabLines = 3;
constexpr double kRowDupContentNcc = 0.90;
constexpr double kRowDupNumberNcc = 0.82;
constexpr double kRowDupClippedContentNcc = 0.93;
// partial 上下合并：竖线 x 对齐得分下限、TAB 弦距容差、至少重叠行数、合并高/参考高区间。
constexpr double kPartialBarlineMinMatch = 0.05;
constexpr double kPartialSpacingTolerance = 2.5;
constexpr int kPartialMaxGapRows = 140;
constexpr double kPartialMinHeightRatio = 0.70;
constexpr double kPartialMaxHeightRatio = 2.00;

struct RowRef {
    std::size_t frame{0};
    std::size_t band{0};
};

// 行模式里的一行：单帧完整行，或两帧 partial 上下合并出来的完整行。
// 合并行坐标以上帧为准：上帧取 [upper_y0, upper_frame.height)，下帧从 lower_skip 取到
// lower_end；lower_shift = 下帧第 0 行在上帧坐标里的行号。
struct RowCandidate {
    std::size_t frame{0};
    std::size_t band{0};
    bool merged{false};
    std::size_t lower_frame{0};
    std::size_t lower_band{0};
    int upper_y0{0};
    int lower_skip{0};
    int lower_end{0};
    int lower_shift{0};
    std::vector<MergePart> merged_from;
    SystemBand meta;        // 合并行：样本坐标（y0=0）里的行结构
    GrayImage sample;       // 合并行：合成灰度样本（去重用）
    double confidence{1.0};
};

int row_band_completeness(const SystemBand& band) {
    return std::min(band.staff_lines, kRowCompleteStaffLines) +
           std::min(band.tab_lines, kRowMinTabLines + 1);
}

bool band_is_complete_row(const SystemBand& band) {
    return band.staff_lines >= kRowCompleteStaffLines && band.tab_lines >= kRowMinTabLines;
}

const GrayImage& candidate_sample(const RowCandidate& candidate,
                                  const std::vector<FrameBands>& frames) {
    return candidate.merged ? candidate.sample : frames[candidate.frame].samples[candidate.band];
}

const SystemBand& candidate_band(const RowCandidate& candidate,
                                 const std::vector<FrameBands>& frames) {
    return candidate.merged ? candidate.meta : frames[candidate.frame].bands[candidate.band];
}

long sample_ink(const GrayImage& sample) {
    long ink = 0;
    for (const uint8_t value : sample.pixels) {
        ink += value < 170 ? 1 : 0;
    }
    return ink;
}

long candidate_ink(const RowCandidate& candidate, const std::vector<FrameBands>& frames) {
    if (candidate.merged) {
        return sample_ink(candidate.sample);
    }
    const SystemBand& band = frames[candidate.frame].bands[candidate.band];
    return band.top_ink + band.bottom_ink;
}

// 候选行涉及的帧集合（合并行跨两帧；同一组里不能出现同一帧的两行）。
void candidate_frames(const RowCandidate& candidate, std::vector<std::size_t>& out) {
    out.push_back(candidate.frame);
    if (candidate.merged && candidate.lower_frame != candidate.frame) {
        out.push_back(candidate.lower_frame);
    }
}

std::size_t find_root(std::vector<std::size_t>& parent, std::size_t index) {
    while (parent[index] != index) {
        parent[index] = parent[parent[index]];
        index = parent[index];
    }
    return index;
}

// 行去重：任意两行的行结构一致 + 内容 NCC + 号行 NCC 时并成一组，每组保留一版；
// 同一帧的两行不可能同内容，所以一组里不能出现同一帧的两行（含合并行的两帧）。
// 返回按 (帧, 带) 升序的代表行。
std::vector<RowCandidate> dedupe_rows(const std::vector<FrameBands>& frames,
                                      const std::vector<RowCandidate>& rows,
                                      std::vector<PurifyWarning>& warnings) {
    std::vector<std::size_t> parent(rows.size());
    std::vector<std::vector<std::size_t>> group_frames(rows.size());
    for (std::size_t index = 0; index < parent.size(); ++index) {
        parent[index] = index;
        candidate_frames(rows[index], group_frames[index]);
    }
    std::vector<double> best_content(rows.size(), -1.0);
    for (std::size_t first = 0; first < rows.size(); ++first) {
        for (std::size_t second = first + 1; second < rows.size(); ++second) {
            const RowCandidate& a = rows[first];
            const RowCandidate& b = rows[second];
            if (a.frame == b.frame) {
                continue;
            }
            const SystemBand& band_a = candidate_band(a, frames);
            const SystemBand& band_b = candidate_band(b, frames);
            const bool one_merged_candidate = a.merged != b.merged;
            bool structure_ok = row_structure_compatible(band_a, band_b);
            if (!structure_ok && one_merged_candidate) {
                // 合并行样本含两帧之间补白的缝隙，band 高比普通行大；一对里只有一行是合并行时
                // 放宽高度比例，只校验行结构与线距。
                structure_ok = band_a.staff_lines == band_b.staff_lines &&
                               std::abs(band_a.tab_lines - band_b.tab_lines) <= 1;
            }
            if (!structure_ok) {
                continue;
            }
            const GrayImage& sample_a = candidate_sample(a, frames);
            const GrayImage& sample_b = candidate_sample(b, frames);
            if (sample_a.empty() || sample_b.empty()) {
                continue;
            }
            const double content = row_content_ncc(sample_a, band_a, sample_b, band_b);
            const bool a_has_number = a.merged || band_a.y0 > kRowTopGluePx;
            const bool b_has_number = b.merged || band_b.y0 > kRowTopGluePx;
            const double number =
                row_number_ncc(sample_a, band_a, a_has_number, sample_b, band_b, b_has_number);
            // 合并行有帧缝/补白，和同内容的完整行比 NCC 会低一点：一对里只有一行是合并行时
            // 放宽内容下限，避免“合并行把已有完整行的重复版本带回来”。
            const double content_floor = one_merged_candidate ? 0.82 : kRowDupContentNcc;
            const double number_floor = one_merged_candidate ? 0.75 : kRowDupNumberNcc;
            const bool duplicate =
                number < 0.0 ? content >= (one_merged_candidate ? 0.88 : kRowDupClippedContentNcc)
                             : (content >= content_floor && number >= number_floor);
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
            best_content[first] = std::max(best_content[first], content);
            best_content[second] = std::max(best_content[second], content);
        }
    }
    std::vector<std::vector<std::size_t>> groups(rows.size());
    for (std::size_t index = 0; index < rows.size(); ++index) {
        groups[find_root(parent, index)].push_back(index);
    }
    std::vector<RowCandidate> kept;
    kept.reserve(rows.size());
    for (std::size_t root = 0; root < groups.size(); ++root) {
        const std::vector<std::size_t>& group = groups[root];
        if (group.empty()) {
            continue;
        }
        std::size_t representative = group.front();
        for (const std::size_t member : group) {
            const RowCandidate& candidate = rows[member];
            const RowCandidate& best = rows[representative];
            const SystemBand& candidate_band_data = candidate_band(candidate, frames);
            const SystemBand& best_band_data = candidate_band(best, frames);
            const int candidate_score = row_band_completeness(candidate_band_data);
            const int best_score = row_band_completeness(best_band_data);
            if (candidate_score != best_score) {
                if (candidate_score > best_score) {
                    representative = member;
                }
                continue;
            }
            // 同等完整度优先单帧完整行：合并行有帧缝，能不用就不用（确定性）。
            if (candidate.merged != best.merged) {
                if (!candidate.merged) {
                    representative = member;
                }
                continue;
            }
            const long candidate_ink_value = candidate_ink(candidate, frames);
            const long best_ink_value = candidate_ink(best, frames);
            if (candidate_ink_value != best_ink_value) {
                if (candidate_ink_value > best_ink_value) {
                    representative = member;
                }
                continue;
            }
            // 同等完整度下优先号行没被帧边切的版本。
            if (candidate_band_data.y0 != best_band_data.y0 &&
                candidate_band_data.y0 > best_band_data.y0) {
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
    std::sort(kept.begin(), kept.end(), [](const RowCandidate& a, const RowCandidate& b) {
        if (a.frame != b.frame) {
            return a.frame < b.frame;
        }
        return a.band < b.band;
    });
    return kept;
}

// partial 合并用的行布局先验：五线线距、TAB 弦距、staff1→tab1 距离、常见 TAB 弦数、
// 参考行高。全部取完整行的中位数/众数，同一份谱面内稳定。
struct RowLayoutPrior {
    double staff_spacing{0.0};
    double tab_spacing{0.0};
    double staff_to_tab{0.0};
    int tab_lines{0};
    int height{0};
    bool valid{false};
};

template <typename T>
T median_of(std::vector<T> values) {
    if (values.empty()) {
        return T{};
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    if (values.size() % 2 == 1) {
        return values[middle];
    }
    return static_cast<T>((static_cast<double>(values[middle - 1]) +
                           static_cast<double>(values[middle])) /
                          2.0);
}

RowLayoutPrior estimate_row_prior(const std::vector<FrameBands>& frames,
                                  const std::vector<RowRef>& complete_rows) {
    RowLayoutPrior prior;
    std::vector<double> staff_gaps;
    std::vector<double> tab_gaps;
    std::vector<double> staff_to_tab;
    std::vector<int> tab_counts;
    std::vector<int> heights;
    for (const RowRef& row : complete_rows) {
        const SystemBand& band = frames[row.frame].bands[row.band];
        if (band.first_line_centers.size() >= 2) {
            const std::vector<int>& centers = band.first_line_centers;
            for (std::size_t index = 1; index < centers.size(); ++index) {
                staff_gaps.push_back(static_cast<double>(centers[index] - centers[index - 1]));
            }
            if (!band.second_line_centers.empty()) {
                staff_to_tab.push_back(static_cast<double>(band.second_line_centers.front() -
                                                           band.first_line_centers.front()));
            }
        }
        if (band.second_line_centers.size() >= 2) {
            const std::vector<int>& centers = band.second_line_centers;
            for (std::size_t index = 1; index < centers.size(); ++index) {
                tab_gaps.push_back(static_cast<double>(centers[index] - centers[index - 1]));
            }
        }
        if (band.tab_lines > 0) {
            tab_counts.push_back(band.tab_lines);
        }
        heights.push_back(band.y1 - band.y0);
    }
    prior.staff_spacing = median_of(staff_gaps);
    prior.tab_spacing = median_of(tab_gaps);
    prior.staff_to_tab = median_of(staff_to_tab);
    if (!tab_counts.empty()) {
        std::sort(tab_counts.begin(), tab_counts.end());
        // 众数（并列取较大），避免个别带多检 1 根线影响。
        int best_count = tab_counts.front();
        std::size_t best_hits = 0;
        for (std::size_t index = 0; index < tab_counts.size();) {
            std::size_t end = index;
            while (end < tab_counts.size() && tab_counts[end] == tab_counts[index]) {
                ++end;
            }
            if (end - index >= best_hits) {
                best_hits = end - index;
                best_count = tab_counts[index];
            }
            index = end;
        }
        prior.tab_lines = best_count;
    }
    prior.height = median_of(heights);
    prior.valid = prior.staff_spacing > 0.0 && prior.tab_spacing > 0.0 &&
                  prior.staff_to_tab > 0.0 && prior.tab_lines > 0;
    return prior;
}

// 从线中心序列里取最接近“预期线距”的连续 count 根（剔除页边残留/漏检造成的杂线）。
std::vector<int> clean_line_centers(const std::vector<int>& centers, int count,
                                    double expected_spacing) {
    if (centers.empty() || count <= 0) {
        return {};
    }
    const int size = static_cast<int>(centers.size());
    const int window = std::min(count, size);
    if (window <= 1) {
        return {centers[0]};
    }
    if (size <= window) {
        return centers;
    }
    int best_begin = 0;
    double best_error = 1e9;
    for (int begin = 0; begin + window <= size; ++begin) {
        std::vector<int> gaps;
        gaps.reserve(static_cast<std::size_t>(window - 1));
        for (int index = begin + 1; index < begin + window; ++index) {
            gaps.push_back(centers[static_cast<std::size_t>(index)] -
                           centers[static_cast<std::size_t>(index - 1)]);
        }
        std::sort(gaps.begin(), gaps.end());
        const double median = static_cast<double>(gaps[gaps.size() / 2]);
        const double error = std::fabs(median - expected_spacing);
        if (error < best_error) {
            best_error = error;
            best_begin = begin;
        }
    }
    return std::vector<int>(centers.begin() + best_begin,
                            centers.begin() + best_begin + window);
}

// 去掉贴帧顶的假线（帧边/裁切边常被检成一根“线”）。
std::vector<int> drop_edge_centers(const std::vector<int>& centers) {
    std::vector<int> cleaned;
    cleaned.reserve(centers.size());
    for (const int center : centers) {
        if (center <= 1) {
            continue;
        }
        cleaned.push_back(center);
    }
    return cleaned;
}

// 竖线（小节线）x 对齐得分：分别取两端“上帧 staff 块”和“下帧 TAB 块”里整列都墨的窄列
// （按连续列聚成线，宽度 >6 的粗块不算小节线），统计上帧竖线能在下帧找到 ±3px 内对应竖线
// 的比例。同一行的 staff 与 TAB 共享小节线 x，不同行的小节线位置不同 → 用来排除错配。
double barline_match_score(const GrayImage& upper, const SystemBand& upper_band,
                           const GrayImage& lower, const SystemBand& lower_band,
                           double staff_spacing) {
    const auto barline_centers = [](const GrayImage& gray, int y0, int y1) {
        std::vector<int> centers;
        const int begin = std::max(0, y0);
        const int end = std::min(y1, gray.height);
        if (end - begin < 8) {
            return centers;
        }
        std::vector<int> columns;
        for (int x = 0; x < gray.width; ++x) {
            int dark = 0;
            for (int y = begin; y < end; ++y) {
                dark += gray.at(x, y) < 170 ? 1 : 0;
            }
            if (dark * 100 >= (end - begin) * 85) {
                columns.push_back(x);
            }
        }
        for (std::size_t index = 0; index < columns.size();) {
            std::size_t run_end = index;
            while (run_end + 1 < columns.size() && columns[run_end + 1] == columns[run_end] + 1) {
                ++run_end;
            }
            const int width = columns[run_end] - columns[index] + 1;
            if (width <= 6) {
                centers.push_back((columns[index] + columns[run_end]) / 2);
            }
            index = run_end + 1;
        }
        return centers;
    };
    const int staff_margin = std::max(2, static_cast<int>(std::lround(staff_spacing * 0.2)));
    const int staff_bottom =
        upper_band.first_line + static_cast<int>(std::lround(staff_spacing * 4.0));
    const std::vector<int> upper_centers =
        barline_centers(upper, upper_band.first_line - staff_margin, staff_bottom + staff_margin);
    const std::vector<int> lower_tab = drop_edge_centers(lower_band.second_line_centers);
    if (lower_tab.size() < 2) {
        return 0.0;
    }
    const std::vector<int> lower_centers =
        barline_centers(lower, lower_tab.front() - staff_margin, lower_tab.back() + staff_margin);
    if (upper_centers.size() < 2 || lower_centers.empty()) {
        return 0.0;
    }
    std::size_t matched = 0;
    for (const int center : upper_centers) {
        for (const int other : lower_centers) {
            if (std::abs(center - other) <= 3) {
                ++matched;
                break;
            }
        }
    }
    return static_cast<double>(matched) / static_cast<double>(upper_centers.size());
}

// partial 合并候选 → RowCandidate；不合条件返回 nullopt。
std::optional<RowCandidate> plan_partial_merge(
    const std::vector<FrameBands>& frames, std::span<const common::Image> images,
    const std::vector<GrayImage>& grays, std::size_t upper_frame, std::size_t upper_band,
    std::size_t lower_frame, std::size_t lower_band, const RowLayoutPrior& prior) {
    const SystemBand& upper_band_data = frames[upper_frame].bands[upper_band];
    const SystemBand& lower_band_data = frames[lower_frame].bands[lower_band];
    const common::Image& upper_image = images[upper_frame];
    const GrayImage& upper_gray = grays[upper_frame];
    const GrayImage& lower_gray = grays[lower_frame];
    // 上帧是帧底切半：staff 可见、TAB 缺失或被切；下帧是帧顶切半：staff 被切、TAB 可见。
    const int upper_staff_target = std::min(
        static_cast<int>(upper_band_data.first_line_centers.size()),
        kRowCompleteStaffLines - lower_band_data.staff_lines);
    const std::vector<int> upper_staff = clean_line_centers(
        upper_band_data.first_line_centers, upper_staff_target, prior.staff_spacing);
    if (upper_staff.size() < 4) {
        return std::nullopt;
    }
    const std::vector<int> lower_tab =
        clean_line_centers(drop_edge_centers(lower_band_data.second_line_centers),
                           prior.tab_lines, prior.tab_spacing);
    if (lower_tab.size() < 2) {
        return std::nullopt;
    }
    const int upper_staff_count = static_cast<int>(upper_staff.size());
    const int upper_tab_count =
        std::min(static_cast<int>(upper_band_data.second_line_centers.size()), prior.tab_lines);
    const int lower_tab_count = static_cast<int>(lower_tab.size());
    if (upper_staff_count + lower_band_data.staff_lines != kRowCompleteStaffLines) {
        return std::nullopt;
    }
    if (upper_tab_count + lower_tab_count != prior.tab_lines) {
        return std::nullopt;
    }
    const int staff_first = upper_staff.front();
    // 布局先验优先用“上帧自己的完整行”量出的 staff1→tab1：同一张截图内行布局一致，
    // 比全局中位数更准（dssxk 各行 d1 在 146–168 之间抖动，用全局中位数会让接缝偏 2–3px）。
    double local_staff_to_tab = prior.staff_to_tab;
    double local_tab_spacing = prior.tab_spacing;
    for (const SystemBand& other_band : frames[upper_frame].bands) {
        if (!band_is_complete_row(other_band) || other_band.first_line_centers.empty() ||
            other_band.second_line_centers.size() < 2) {
            continue;
        }
        local_staff_to_tab = static_cast<double>(other_band.second_line_centers.front() -
                                                  other_band.first_line_centers.front());
        std::vector<double> local_gaps;
        for (std::size_t index = 1; index < other_band.second_line_centers.size(); ++index) {
            local_gaps.push_back(static_cast<double>(other_band.second_line_centers[index] -
                                                     other_band.second_line_centers[index - 1]));
        }
        local_tab_spacing = median_of(local_gaps);
        break;
    }
    // 上帧已有部分 TAB 弦时，从它的实际位置续推；否则用布局先验。
    double predicted_tab_first = static_cast<double>(staff_first) + local_staff_to_tab;
    if (upper_tab_count > 0 && !upper_band_data.second_line_centers.empty()) {
        predicted_tab_first = static_cast<double>(
            upper_staff.front() + (upper_band_data.second_line_centers.front() -
                                   upper_band_data.first_line_centers.front()));
    }
    predicted_tab_first += static_cast<double>(upper_tab_count) * local_tab_spacing;
    const int lower_shift = static_cast<int>(std::lround(predicted_tab_first)) - lower_tab.front();
    // 两帧可能刚好没有重叠（帧缝落在 staff→TAB 之间的大空白里），允许最多 kPartialMaxGapRows
    // 行的无覆盖区，合成时补白；超过则说明配对/几何不对。
    if (lower_shift < 0 || lower_shift > upper_image.height + kPartialMaxGapRows) {
        return std::nullopt;
    }
    // TAB 弦距/残差校验：下帧最后一根弦在上帧坐标里应落在按先验推算的位置。
    const double predicted_last_tab = staff_first + local_staff_to_tab +
                                      static_cast<double>(prior.tab_lines - 1) * local_tab_spacing;
    const double actual_last_tab = static_cast<double>(lower_tab.back() + lower_shift);
    if (std::fabs(actual_last_tab - predicted_last_tab) > kPartialSpacingTolerance) {
        return std::nullopt;
    }
    const double barline_score =
        barline_match_score(upper_gray, upper_band_data, lower_gray, lower_band_data,
                            prior.staff_spacing);
    if (barline_score < kPartialBarlineMinMatch) {
        return std::nullopt;
    }
    // 上帧行顶：从 first_line 往上找号行内容块顶（不越过上一条系统带底）。
    const int previous_bound =
        upper_band > 0 ? frames[upper_frame].bands[upper_band - 1].y1 : 0;
    const int upper_y0 = find_content_top(upper_gray, previous_bound,
                                          upper_band_data.first_line);
    if (upper_y0 < 0 || upper_y0 >= upper_band_data.first_line) {
        return std::nullopt;
    }
    const int extra_bottom = band_extra_bottom(images[lower_frame].height);
    int lower_end = std::min(images[lower_frame].height, lower_band_data.y1 + extra_bottom);
    if (lower_band + 1 < frames[lower_frame].bands.size()) {
        lower_end = std::min(lower_end, frames[lower_frame].bands[lower_band + 1].y0);
    }
    if (lower_end <= lower_band_data.y0) {
        return std::nullopt;
    }
    const int merged_height = lower_shift + lower_end - upper_y0;
    const double height_ratio =
        static_cast<double>(merged_height) / static_cast<double>(std::max(1, prior.height));
    if (height_ratio < kPartialMinHeightRatio || height_ratio > kPartialMaxHeightRatio) {
        return std::nullopt;
    }
    RowCandidate candidate;
    candidate.frame = upper_frame;
    candidate.band = upper_band;
    candidate.merged = true;
    candidate.lower_frame = lower_frame;
    candidate.lower_band = lower_band;
    candidate.upper_y0 = upper_y0;
    candidate.lower_skip = 0;
    candidate.lower_end = lower_end;
    candidate.lower_shift = lower_shift;
    candidate.confidence = barline_score;
    candidate.merged_from.push_back(
        MergePart{static_cast<int>(upper_frame), upper_y0, upper_image.height});
    candidate.merged_from.push_back(MergePart{static_cast<int>(lower_frame), 0, lower_end});
    // 合成灰度样本（页面坐标以上帧为准，t 从 upper_y0 起）：上帧 → 下帧；两帧之间留白。
    candidate.sample.width = std::min(upper_gray.width, lower_gray.width);
    candidate.sample.height = merged_height;
    candidate.sample.pixels.assign(
        static_cast<std::size_t>(candidate.sample.width) *
            static_cast<std::size_t>(candidate.sample.height),
        255);
    for (int offset = 0; offset < merged_height; ++offset) {
        const int coordinate = upper_y0 + offset;
        const uint8_t* source = nullptr;
        if (coordinate < upper_gray.height && coordinate >= 0) {
            source = upper_gray.pixels.data() + upper_gray.index(0, coordinate);
        } else {
            const int lower_row = coordinate - lower_shift;
            if (lower_row >= 0 && lower_row < lower_gray.height) {
                source = lower_gray.pixels.data() + lower_gray.index(0, lower_row);
            }
        }
        if (source == nullptr) {
            continue;
        }
        std::copy(source, source + candidate.sample.width,
                  candidate.sample.pixels.data() + candidate.sample.index(0, offset));
    }
    candidate.meta.y0 = 0;
    candidate.meta.y1 = merged_height;
    candidate.meta.first_line = upper_band_data.first_line - upper_y0;
    candidate.meta.staff_lines = kRowCompleteStaffLines;
    candidate.meta.tab_lines = upper_tab_count + lower_tab_count;
    candidate.meta.first_line_centers.reserve(upper_staff.size());
    for (const int center : upper_staff) {
        candidate.meta.first_line_centers.push_back(center - upper_y0);
    }
    candidate.meta.second_line_centers.reserve(
        static_cast<std::size_t>(candidate.meta.tab_lines));
    for (const int center : upper_band_data.second_line_centers) {
        const int shifted = center - upper_y0;
        if (shifted >= 0 && shifted < merged_height) {
            candidate.meta.second_line_centers.push_back(shifted);
        }
    }
    for (const int center : lower_tab) {
        const int shifted = center + lower_shift - upper_y0;
        if (shifted >= 0 && shifted < merged_height) {
            candidate.meta.second_line_centers.push_back(shifted);
        }
    }
    std::sort(candidate.meta.second_line_centers.begin(),
              candidate.meta.second_line_centers.end());
    // 上下白边墨迹：按样本顶部 1/4 与底部 1/8 统计（只作代表行取舍的辅助分）。
    const int top_strip = std::max(8, merged_height / 4);
    const int bottom_strip = std::max(8, merged_height / 8);
    for (int y = 0; y < std::min(merged_height, top_strip); ++y) {
        const uint8_t* row = candidate.sample.pixels.data() + candidate.sample.index(0, y);
        for (int x = 0; x < candidate.sample.width; ++x) {
            candidate.meta.top_ink += row[x] < 170 ? 1 : 0;
        }
    }
    for (int y = std::max(0, merged_height - bottom_strip); y < merged_height; ++y) {
        const uint8_t* row = candidate.sample.pixels.data() + candidate.sample.index(0, y);
        for (int x = 0; x < candidate.sample.width; ++x) {
            candidate.meta.bottom_ink += row[x] < 170 ? 1 : 0;
        }
    }
    return candidate;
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
                                 std::span<const Mask> masks, const PurifyOptions& options,
                                 int* row_count) {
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

    // 帧灰度按需构建（只有存在 partial 的帧 / 其配对候选帧才需要）。
    std::vector<GrayImage> grays(frames.size());
    std::vector<bool> gray_ready(frames.size(), false);
    const auto ensure_gray = [&](std::size_t frame_index) -> const GrayImage& {
        if (!gray_ready[frame_index]) {
            grays[frame_index] = to_gray(images[frame_index]);
            gray_ready[frame_index] = true;
        }
        return grays[frame_index];
    };

    // 1) 收集完整行与帧顶/帧底切半的 partial 行。
    std::vector<RowRef> complete_rows;
    std::vector<RowRef> bottom_fragments;   // 帧底切半：staff 可见、TAB 缺/被切
    std::vector<RowRef> top_fragments;      // 帧顶切半：staff 被切、TAB 可见
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        const FrameBands& frame = frames[frame_index];
        const int frame_height = images[frame_index].height;
        for (std::size_t band_index = 0; band_index < frame.bands.size(); ++band_index) {
            const SystemBand& band = frame.bands[band_index];
            if (band_is_complete_row(band)) {
                complete_rows.push_back(RowRef{frame_index, band_index});
                continue;
            }
            const bool touches_bottom = band.y1 >= frame_height - 8;
            const bool touches_top = band.y0 <= kRowTopGluePx;
            if (touches_bottom && band.staff_lines >= 4) {
                bottom_fragments.push_back(RowRef{frame_index, band_index});
            } else if (touches_top && band.staff_lines < 4 && band.tab_lines >= 1) {
                top_fragments.push_back(RowRef{frame_index, band_index});
            }
        }
    }
    const std::size_t partial_total = bottom_fragments.size() + top_fragments.size();
    const RowLayoutPrior prior = estimate_row_prior(frames, complete_rows);
    const int complete_tab_lines =
        prior.valid ? prior.tab_lines : std::max(1, kRowMinTabLines + 1);

    // 2) partial 跨帧配对：上帧 staff 半行 + 下帧 TAB 半行，按竖线 x 对齐得分择优。
    struct MergePlanCandidate {
        RowCandidate row;
        double score{0.0};
    };
    std::vector<MergePlanCandidate> plans;
    std::vector<int> frame_order;
    if (!bottom_fragments.empty() && !top_fragments.empty()) {
        frame_order = estimate_frame_order(images, effective_min_overlap(options.min_overlap));
    }
    for (const RowRef& bottom : bottom_fragments) {
        const FrameBands& bottom_frame = frames[bottom.frame];
        if (bottom_frame.bands[bottom.band].tab_lines >= complete_tab_lines) {
            continue;
        }
        // 帧底切半行缺的下半部分在“按帧序紧随其后”的帧的帧顶：逐个后继帧找帧顶切半行，
        // 前 3 个后继里能合并就采用（允许中间一帧的帧顶那半行没被检出）。
        std::size_t order_position = frame_order.size();
        for (std::size_t index = 0; index < frame_order.size(); ++index) {
            if (frame_order[index] == static_cast<int>(bottom.frame)) {
                order_position = index;
                break;
            }
        }
        if (order_position >= frame_order.size()) {
            continue;
        }
        bool merged_this = false;
        for (std::size_t step = 1; step <= 3 && !merged_this; ++step) {
            if (order_position + step >= frame_order.size()) {
                break;
            }
            const std::size_t successor = static_cast<std::size_t>(frame_order[order_position + step]);
            for (const RowRef& top : top_fragments) {
                if (top.frame != successor) {
                    continue;
                }
                const FrameBands& top_frame = frames[top.frame];
                if (top_frame.bands[top.band].staff_lines != 0) {
                    continue;
                }
                ensure_gray(bottom.frame);
                ensure_gray(top.frame);
                if (auto merged = plan_partial_merge(frames, images, grays, bottom.frame,
                                                     bottom.band, top.frame, top.band, prior)) {
                    MergePlanCandidate plan;
                    plan.score = merged->confidence;
                    plan.row = std::move(*merged);
                    plans.push_back(std::move(plan));
                    merged_this = true;
                    break;
                }
            }
        }
    }
    std::sort(plans.begin(), plans.end(),
              [](const MergePlanCandidate& first, const MergePlanCandidate& second) {
                  if (first.score != second.score) {
                      return first.score > second.score;
                  }
                  if (first.row.frame != second.row.frame) {
                      return first.row.frame < second.row.frame;
                  }
                  if (first.row.band != second.row.band) {
                      return first.row.band < second.row.band;
                  }
                  return first.row.lower_frame < second.row.lower_frame;
              });
    std::vector<bool> used(bottom_fragments.size() + top_fragments.size(), false);
    std::vector<RowCandidate> merged_rows;
    std::vector<std::string> merged_warnings;
    for (const MergePlanCandidate& plan : plans) {
        std::size_t bottom_index = bottom_fragments.size();
        for (std::size_t index = 0; index < bottom_fragments.size(); ++index) {
            if (bottom_fragments[index].frame == plan.row.frame &&
                bottom_fragments[index].band == plan.row.band) {
                bottom_index = index;
                break;
            }
        }
        if (bottom_index >= bottom_fragments.size() || used[bottom_index]) {
            continue;
        }
        std::size_t top_index = top_fragments.size();
        for (std::size_t index = 0; index < top_fragments.size(); ++index) {
            if (top_fragments[index].frame == plan.row.lower_frame &&
                top_fragments[index].band == plan.row.lower_band) {
                top_index = index;
                break;
            }
        }
        if (top_index >= top_fragments.size() || used[bottom_fragments.size() + top_index]) {
            continue;
        }
        used[bottom_index] = true;
        used[bottom_fragments.size() + top_index] = true;
        const RowRef& top_ref = top_fragments[top_index];
        const SystemBand& top_band = frames[top_ref.frame].bands[top_ref.band];
        merged_warnings.push_back(
            "row mode: merged partial row frame " + std::to_string(plan.row.frame) + " band " +
            std::to_string(plan.row.band) + " [row " + std::to_string(plan.row.upper_y0) + "," +
            std::to_string(images[plan.row.frame].height) + ") + frame " +
            std::to_string(plan.row.lower_frame) + " band " +
            std::to_string(top_ref.band) + " [1," + std::to_string(plan.row.lower_end) +
            ") (shift=" + std::to_string(plan.row.lower_shift) + ", profile=" +
            std::to_string(plan.score) + ")");
        merged_rows.push_back(plan.row);
    }
    for (const std::string& message : merged_warnings) {
        PurifyWarning warning;
        warning.code = "row_partial_merged";
        warning.message = message;
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
    }
    // 未合并的 partial 仍按帧丢弃并记 warning（保留原格式，作为下一步/诊断证据）。
    std::vector<std::string> dropped_per_frame(frames.size());
    for (std::size_t index = 0; index < bottom_fragments.size(); ++index) {
        if (used[index]) {
            continue;
        }
        const RowRef& ref = bottom_fragments[index];
        const SystemBand& band = frames[ref.frame].bands[ref.band];
        std::string& text = dropped_per_frame[ref.frame];
        if (!text.empty()) {
            text += "; ";
        }
        text += "y=[" + std::to_string(band.y0) + "," + std::to_string(band.y1) +
                ") staff=" + std::to_string(band.staff_lines) +
                " tab=" + std::to_string(band.tab_lines);
    }
    for (std::size_t index = 0; index < top_fragments.size(); ++index) {
        if (used[bottom_fragments.size() + index]) {
            continue;
        }
        const RowRef& ref = top_fragments[index];
        const SystemBand& band = frames[ref.frame].bands[ref.band];
        std::string& text = dropped_per_frame[ref.frame];
        if (!text.empty()) {
            text += "; ";
        }
        text += "y=[" + std::to_string(band.y0) + "," + std::to_string(band.y1) +
                ") staff=" + std::to_string(band.staff_lines) +
                " tab=" + std::to_string(band.tab_lines);
    }
    for (std::size_t frame_index = 0; frame_index < frames.size(); ++frame_index) {
        if (dropped_per_frame[frame_index].empty()) {
            continue;
        }
        PurifyWarning warning;
        warning.code = "row_partial_dropped";
        warning.message = "row mode: frame " + std::to_string(frame_index) +
                          " dropped partial row(s): " + dropped_per_frame[frame_index];
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
    }
    if (complete_rows.empty() && merged_rows.empty()) {
        PurifyWarning warning;
        warning.code = "row_mode_fallback";
        warning.message =
            "row mode: no complete rows detected; falling back to ordered system stitching";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
        return stitch_systems_ordered(images, masks, options);
    }

    // 3) 完整行 + 合并行一起做内容去重。
    std::vector<RowCandidate> candidates;
    candidates.reserve(complete_rows.size() + merged_rows.size());
    for (const RowRef& ref : complete_rows) {
        RowCandidate candidate;
        candidate.frame = ref.frame;
        candidate.band = ref.band;
        candidates.push_back(std::move(candidate));
    }
    for (RowCandidate& merged : merged_rows) {
        candidates.push_back(std::move(merged));
    }
    const std::vector<RowCandidate> rows = dedupe_rows(frames, candidates, out.warnings);

    // 4) 打包成页：行间留 kBandGapPx，页高受 max_side_px 限制。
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
    const auto append_band_image = [&](const common::Image& band_image, const Mask& band_mask,
                                       int source_frame, int secondary_source_frame,
                                       const std::vector<MergePart>& merged_from,
                                       double confidence) {
        const int band_height = band_image.height;
        if (band_height <= 0) {
            return;
        }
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
        if (page.sources.empty() || page.sources.back() != source_frame) {
            page.sources.push_back(source_frame);
        }
        if (secondary_source_frame >= 0 && secondary_source_frame != source_frame &&
            (page.sources.empty() || page.sources.back() != secondary_source_frame)) {
            page.sources.push_back(secondary_source_frame);
        }
        if (!merged_from.empty()) {
            SystemOrigin origin;
            origin.band = common::Rect{0, old_height + gap, page_width, band_height};
            origin.merged_from = merged_from;
            origin.merge_confidence = confidence;
            page.system_origins.push_back(std::move(origin));
        }
    };

    for (const RowCandidate& row : rows) {
        if (!row.merged) {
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
            Mask band_mask =
                row.frame < masks.size()
                    ? crop_band_mask(masks[row.frame], crop_band, page_width)
                    : make_mask(page_width, band_image.height);
            append_band_image(band_image, band_mask, static_cast<int>(row.frame), -1, {}, 1.0);
            continue;
        }
        // 合并行：上帧 [upper_y0, 上帧高) + 下帧 [0, lower_end)，两帧之间可能留白。
        const common::Image& upper_image = images[row.frame];
        const common::Image& lower_image = images[row.lower_frame];
        const int merged_height = row.meta.y1;
        common::Image band_image;
        band_image.width = page_width;
        band_image.height = merged_height;
        band_image.channels = 3;
        band_image.pixels.assign(band_image.byte_size(), 255);
        const Mask empty_mask;
        const Mask& upper_mask = row.frame < masks.size() ? masks[row.frame] : empty_mask;
        const Mask& lower_mask =
            row.lower_frame < masks.size() ? masks[row.lower_frame] : empty_mask;
        Mask band_mask = make_mask(page_width, merged_height);
        for (int offset = 0; offset < merged_height; ++offset) {
            const int coordinate = row.upper_y0 + offset;
            const common::Image* source_image = nullptr;
            const Mask* source_mask = nullptr;
            int source_row = 0;
            if (coordinate >= 0 && coordinate < upper_image.height) {
                source_image = &upper_image;
                source_mask = &upper_mask;
                source_row = coordinate;
            } else {
                const int lower_row = coordinate - row.lower_shift;
                if (lower_row >= 0 && lower_row < lower_image.height) {
                    source_image = &lower_image;
                    source_mask = &lower_mask;
                    source_row = lower_row;
                }
            }
            if (source_image == nullptr) {
                continue;
            }
            const int copy_width = std::min(page_width, source_image->width);
            std::copy(source_image->row(source_row),
                      source_image->row(source_row) +
                          static_cast<std::size_t>(copy_width) * source_image->channels,
                      band_image.row(offset));
            if (!source_mask->empty() && source_mask->width == page_width &&
                source_row < source_mask->height) {
                std::copy(source_mask->bits.data() + source_mask->index(0, source_row),
                          source_mask->bits.data() + source_mask->index(0, source_row) +
                              copy_width,
                          band_mask.bits.data() + band_mask.index(0, offset));
            }
        }
        append_band_image(band_image, band_mask, static_cast<int>(row.frame),
                          static_cast<int>(row.lower_frame), row.merged_from, row.confidence);
    }
    flush_page();
    if (row_count != nullptr) {
        *row_count = static_cast<int>(rows.size());
    }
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
                      std::to_string(complete_rows.size()) + " complete rows + " +
                      std::to_string(merged_rows.size()) + " merged partial rows (" +
                      std::to_string(partial_total) + " partials, " +
                      std::to_string(partial_total - merged_rows.size() * 2) +
                      " dropped, " + std::to_string(candidates.size() - rows.size()) +
                      " duplicates) -> " + std::to_string(rows.size()) + " unique rows on " +
                      std::to_string(out.pages.size()) + " page(s); page adaptive cuts=" +
                      page_cuts + "; input order check=" + std::to_string(order_check.matched) +
                      "/" + std::to_string(order_check.pairs);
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

std::vector<int> estimate_frame_order(std::span<const common::Image> images, double min_overlap) {
    const int count = static_cast<int>(images.size());
    std::vector<int> order;
    order.reserve(images.size());
    if (count <= 0) {
        return order;
    }
    std::vector<GrayImage> smalls;
    smalls.reserve(images.size());
    for (const common::Image& image : images) {
        smalls.push_back(column_sample(to_gray(image), 96));
    }
    std::vector<double> scores(static_cast<std::size_t>(count) * static_cast<std::size_t>(count),
                               -1.0);
    for (int from = 0; from < count; ++from) {
        for (int to = 0; to < count; ++to) {
            if (from == to) {
                continue;
            }
            scores[static_cast<std::size_t>(from) * count + to] =
                frame_pair_overlap_score(smalls[static_cast<std::size_t>(from)],
                                         smalls[static_cast<std::size_t>(to)], min_overlap);
        }
    }
    const auto score = [&](int from, int to) {
        return scores[static_cast<std::size_t>(from) * count + to];
    };
    // 起点：最不像有前驱的帧（最大入边分数最小），同分取输入顺序靠前者。
    int start = 0;
    double start_incoming = 1e9;
    for (int candidate = 0; candidate < count; ++candidate) {
        double incoming = -1e9;
        for (int from = 0; from < count; ++from) {
            if (from != candidate) {
                incoming = std::max(incoming, score(from, candidate));
            }
        }
        if (incoming < start_incoming) {
            start_incoming = incoming;
            start = candidate;
        }
    }
    std::vector<bool> visited(static_cast<std::size_t>(count), false);
    int current = start;
    visited[static_cast<std::size_t>(current)] = true;
    order.push_back(current);
    while (static_cast<int>(order.size()) < count) {
        int best_next = -1;
        double best_score = -2.0;
        for (int candidate = 0; candidate < count; ++candidate) {
            if (visited[static_cast<std::size_t>(candidate)]) {
                continue;
            }
            const double candidate_score = score(current, candidate);
            if (candidate_score > best_score) {
                best_score = candidate_score;
                best_next = candidate;
            }
        }
        if (best_next < 0) {
            break;
        }
        visited[static_cast<std::size_t>(best_next)] = true;
        order.push_back(best_next);
        current = best_next;
    }
    return order;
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
                                    std::span<const Mask> masks, const PurifyOptions& options,
                                    int* row_count) {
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
    // 旧路径的相邻带去重对“帧缝切半/跳帧”输入可能不足（dssxk ordered 会留下重复行，
    // 49 systems vs 42 unique）。在输出前对整个序列做一次行级内容去重：行结构一致 +
    // 行内容 NCC + 号行 NCC，保留更完整的一份。有序单元（hanabi/stay/yuai）本来就无重复，
    // 这一步不改变它们的序列 → 输出与基线逐字节一致。
    const auto row_better = [&frames](const BandRef& candidate, const BandRef& kept) {
        const SystemBand& candidate_band = frames[candidate.frame].bands[candidate.band];
        const SystemBand& kept_band = frames[kept.frame].bands[kept.band];
        const int candidate_completeness = row_band_completeness(candidate_band);
        const int kept_completeness = row_band_completeness(kept_band);
        if (candidate_completeness != kept_completeness) {
            return candidate_completeness > kept_completeness;
        }
        const long candidate_ink = candidate_band.top_ink + candidate_band.bottom_ink;
        const long kept_ink = kept_band.top_ink + kept_band.bottom_ink;
        if (candidate_ink != kept_ink) {
            return candidate_ink > kept_ink;
        }
        // 同等完整度下优先号行没被帧边切的版本（band 顶离帧顶更远）。
        return candidate_band.y0 > kept_band.y0;
    };
    std::vector<BandRef> deduped_sequence;
    deduped_sequence.reserve(sequence.size());
    const auto drop_warning = [&out](const BandRef& dropped, const BandRef& kept, double content) {
        PurifyWarning warning;
        warning.code = "system_duplicate_dropped";
        warning.message = "system bands: frame " + std::to_string(dropped.frame) + " band " +
                          std::to_string(dropped.band) + " duplicate of frame " +
                          std::to_string(kept.frame) + " band " + std::to_string(kept.band) +
                          " (content_ncc=" + std::to_string(content) +
                          "); kept the more complete copy";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
    };
    for (const BandRef& ref : sequence) {
        // 带跨帧合并/prepend 证据的 ref 不参与去重，避免破坏已确认的接缝结构。
        const bool has_merge_evidence =
            ref.merging() || ref.prepend_frame >= 0 || ref.clamp_y1 >= 0 ||
            !ref.merged_from.empty();
        bool handled = false;
        if (!has_merge_evidence) {
            const FrameBands& candidate_frame = frames[ref.frame];
            if (ref.band < candidate_frame.samples.size()) {
                for (BandRef& kept : deduped_sequence) {
                    if (kept.frame == ref.frame || kept.merging() || kept.prepend_frame >= 0 ||
                        kept.clamp_y1 >= 0 || !kept.merged_from.empty()) {
                        continue;
                    }
                    const FrameBands& kept_frame = frames[kept.frame];
                    if (kept.band >= kept_frame.samples.size()) {
                        continue;
                    }
                    if (!row_structure_compatible(candidate_frame.bands[ref.band],
                                                  kept_frame.bands[kept.band])) {
                        continue;
                    }
                    const double content = row_content_ncc(
                        candidate_frame.samples[ref.band], candidate_frame.bands[ref.band],
                        kept_frame.samples[kept.band], kept_frame.bands[kept.band]);
                    const double number = row_number_ncc(
                        candidate_frame.samples[ref.band], candidate_frame.bands[ref.band],
                        candidate_frame.bands[ref.band].y0 > kRowTopGluePx,
                        kept_frame.samples[kept.band], kept_frame.bands[kept.band],
                        kept_frame.bands[kept.band].y0 > kRowTopGluePx);
                    const bool matched =
                        number < 0.0 ? content >= 0.93 : (content >= 0.90 && number >= 0.82);
                    if (!matched) {
                        continue;
                    }
                    if (row_better(ref, kept)) {
                        drop_warning(kept, ref, content);
                        kept = ref;
                    } else {
                        drop_warning(ref, kept, content);
                    }
                    handled = true;
                    break;
                }
            }
        }
        if (!handled) {
            deduped_sequence.push_back(ref);
        }
    }
    if (row_count != nullptr) {
        *row_count = static_cast<int>(deduped_sequence.size());
    }
    for (const BandRef& ref : deduped_sequence) {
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
            int ordered_rows = 0;
            StitchOutput ordered = stitch_systems_ordered(images, masks, options, &ordered_rows);
            // 旧路径的相邻带去重对“帧缝切半/跳帧”输入可能不足（dssxk ordered 会留下重复行）。
            // 行数明显多于行模式的 unique 行数时，说明旧输出里还有重复行 → 改用行模式
            // 的行级内容去重输出。无重复的有序单元（hanabi/stay/yuai）行数不满足回退条件，
            // 仍返回旧路径，输出与基线逐字节一致。
            int row_mode_rows = 0;
            StitchOutput row_output = stitch_systems_rows(images, masks, options, &row_mode_rows);
            constexpr int kFallbackExtraRows = 2;
            if (ordered_rows > row_mode_rows + kFallbackExtraRows) {
                PurifyWarning warning;
                warning.code = "row_mode_fallback_duplicates";
                warning.message =
                    "row mode: ordered stitch produced " + std::to_string(ordered_rows) +
                    " rows vs " + std::to_string(row_mode_rows) +
                    " unique rows from row mode (input order check " +
                    std::to_string(check.matched) + "/" + std::to_string(check.pairs) +
                    "); switched to row mode for row-level dedupe";
                warning.where = std::nullopt;
                row_output.warnings.push_back(std::move(warning));
                return row_output;
            }
            PurifyWarning warning;
            warning.code = "row_mode_skipped_ordered_input";
            warning.message =
                "row mode skipped: input order looks reliable (" +
                std::to_string(check.matched) + "/" + std::to_string(check.pairs) +
                " adjacent frame pairs overlap or merge; ordered rows=" +
                std::to_string(ordered_rows) + ", row-mode unique rows=" +
                std::to_string(row_mode_rows) + "); used ordered stitch path";
            warning.where = std::nullopt;
            ordered.warnings.push_back(std::move(warning));
            return ordered;
        }
    }
    return stitch_systems_rows(images, masks, options);
}

}  // namespace aiaomr::purify::detail
