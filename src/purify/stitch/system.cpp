#include "system.hpp"
#include "cut_plan.hpp"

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
#include "system_rows.hpp"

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

}  // namespace

// 旧路径的 P2.5 半系统合并候选判定；行模式的“输入顺序可信”检测复用同一判据。
bool has_frame_merge_candidate(std::span<const common::Image> images,
                               const std::vector<FrameBands>& frames, std::size_t upper_index,
                               std::size_t lower_index) {
    return plan_frame_merge(images, frames, upper_index, lower_index).candidate;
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
    const int max_side = effective_page_max_side(options);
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
        if (page.mask.height != page.image.height || page.mask.width != page.image.width) {
            page.mask = make_mask(page.image.width, page.image.height);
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
    const auto append_band = [&](const BandRef& ref, const FrameBands& frame,
                                 bool allow_page_break = true) {
        const SystemBand& band = frame.bands[ref.band];
        const int source = static_cast<int>(ref.frame);
        const common::Image& source_image = images[static_cast<std::size_t>(source)];
        const int source_height = source_image.height;
        // ordered_sequence + preserve_input_pages：每页宽度用该输入页自己的宽度（不取全局 min，
        // 避免静默裁窄不同宽输入）；旧滚动路径仍用全局 min 宽保证拼页一致。
        const bool per_page_width = options.preserve_input_pages &&
                                    options.stitch_domain == StitchDomain::kOrderedSequence;
        const int band_width = per_page_width ? source_image.width : page_width;
        // 输出时给系统带留足白边：检测带本身很窄，这里额外扩上 6%/下 5% 页高；
        // 只在同一帧内与相邻 band 的边界夹住，避免重叠；首/尾带直接用页面边界。
        const int extra_top = band_extra_top(source_height);
        const int extra_bottom = band_extra_bottom(source_height);
        int out_y0 = std::max(0, band.y0 - extra_top);
        // 号行从上一帧补回时，本帧顶部那几行是被切掉一半的字（会和补回的号重叠），跳过。
        if (ref.prepend_frame >= 0 && band.first_line > 0) {
            // 半截号行行数固定 6px（TODO task-67：改 staff spacing/线厚比例）。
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
            crop_band_image(source_image, crop_band, band_width);
        Mask band_mask =
            static_cast<std::size_t>(source) < masks.size()
                ? crop_band_mask(masks[static_cast<std::size_t>(source)], crop_band, band_width)
                : make_mask(band_width, band_height);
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
                images[static_cast<std::size_t>(ref.prepend_frame)], strip_band, band_width);
            common::Image combined;
            combined.width = band_width;
            combined.height = strip.height + band_image.height;
            combined.channels = 3;
            combined.pixels.assign(combined.byte_size(), 255);
            for (int y = 0; y < strip.height; ++y) {
                std::copy(strip.row(y), strip.row(y) + band_width * 3, combined.row(y));
            }
            for (int y = 0; y < band_image.height; ++y) {
                std::copy(band_image.row(y), band_image.row(y) + band_width * 3,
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
                images[static_cast<std::size_t>(ref.merge_frame)], prefix_band, band_width);
            Mask prefix_mask =
                static_cast<std::size_t>(ref.merge_frame) < masks.size()
                    ? crop_band_mask(masks[static_cast<std::size_t>(ref.merge_frame)],
                                     prefix_band, band_width)
                    : make_mask(band_width, prefix_height);
            common::Image combined;
            combined.width = band_width;
            combined.height = prefix_height + band_image.height;
            combined.channels = 3;
            combined.pixels.assign(combined.byte_size(), 255);
            for (int y = 0; y < prefix.height; ++y) {
                std::copy(prefix.row(y), prefix.row(y) + band_width * 3, combined.row(y));
            }
            for (int y = 0; y < band_image.height; ++y) {
                std::copy(band_image.row(y), band_image.row(y) + band_width * 3,
                          combined.row(prefix_height + y));
            }
            band_image = std::move(combined);
            band_height = band_image.height;
            merged_band_mask = make_mask(band_width, band_height);
            for (int y = 0; y < prefix_mask.height && y < band_height; ++y) {
                std::copy(prefix_mask.bits.data() + prefix_mask.index(0, y),
                          prefix_mask.bits.data() + prefix_mask.index(0, y) + band_width,
                          merged_band_mask.bits.data() + merged_band_mask.index(0, y));
            }
            for (int y = 0; y < band_mask.height && prefix_height + y < band_height; ++y) {
                std::copy(band_mask.bits.data() + band_mask.index(0, y),
                          band_mask.bits.data() + band_mask.index(0, y) + band_width,
                          merged_band_mask.bits.data() +
                              merged_band_mask.index(0, prefix_height + y));
            }
            has_merged_mask = true;
        }
        // ordered_sequence + preserve_input_pages：source frame 变化即页边界（页序=输入页序），
        // 同一帧内仍按 max_stitch_height 切页；flush 后下一帧的行不会补回上一页。
        const bool source_frame_boundary =
            !page.sources.empty() && page.sources.back() != source;
        if (allow_page_break) {
            if (options.preserve_input_pages &&
                options.stitch_domain == StitchDomain::kOrderedSequence &&
                page.image.height > 0 && source_frame_boundary) {
                flush_page();
            }
            if (page.image.height > 0 &&
                page.image.height + kBandGapPx + band_height > max_stitch_height) {
                flush_page();
            }
        }
        const bool first_on_page = page.image.height == 0;
        if (first_on_page) {
            page.image.width = band_width;
            page.mask = make_mask(band_width, 0);
        }
        if (first_on_page) {
            page.image.width = band_width;
        }
        const bool frame_boundary =
            !page.sources.empty() && page.sources.back() != source;
        const int gap = first_on_page ? 0 : kBandGapPx;
        if (frame_boundary) {
            page.seams.push_back(page.image.height);
        }
        const int old_height = page.image.height;
        const int new_height = old_height + gap + band_height;
        common::Image merged;
        merged.width = band_width;
        merged.height = new_height;
        merged.channels = 3;
        merged.pixels.assign(merged.byte_size(), 255);
        for (int y = 0; y < old_height; ++y) {
            std::copy(page.image.row(y), page.image.row(y) + band_width * 3, merged.row(y));
        }
        for (int y = 0; y < band_height; ++y) {
            std::copy(band_image.row(y), band_image.row(y) + band_width * 3,
                      merged.row(old_height + gap + y));
        }
        Mask page_band_mask = has_merged_mask ? std::move(merged_band_mask) : std::move(band_mask);
        Mask merged_mask = make_mask(band_width, new_height);
        for (int y = 0; y < old_height && y < page.mask.height; ++y) {
            std::copy(page.mask.bits.data() + page.mask.index(0, y),
                      page.mask.bits.data() + page.mask.index(0, y) + band_width,
                      merged_mask.bits.data() + merged_mask.index(0, y));
        }
        for (int y = 0; y < band_height && y < page_band_mask.height; ++y) {
            std::copy(page_band_mask.bits.data() + page_band_mask.index(0, y),
                      page_band_mask.bits.data() + page_band_mask.index(0, y) + band_width,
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
                // 小节号行补回（号被帧顶切掉会读成 0，用上帧补回）。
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
    // 旧路径的相邻带去重对“帧缝切半/跳帧”输入可能不足（帧缝切半/跳帧输入会留下重复行，
    // 49 systems vs 42 unique）。在输出前对整个序列做一次行级内容去重：行结构一致 +
    // 行内容 NCC + 号行 NCC，保留更完整的一份。本来就无重复的有序单元，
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
    // ---- task-77：preserve 页序按输入帧分组 ----
    // dedupe/merge 可能把后一帧的 band 保留到前一帧 band 之前（kept=ref 替换），序列不再按帧
    // 单调；preserve 下 plan_pages 只按“连续同帧”切页，会导致同帧页被后续帧页夹开
    // （stay/yuai page_sources 0,1,2,3,4,3,5,4,5...）。这里按 source frame 稳定分组：
    // 页序=输入帧序，帧内 band 顺序不变；单帧超高仍可多页，但不会穿插其他帧。
    if (options.preserve_input_pages &&
        options.stitch_domain == StitchDomain::kOrderedSequence) {
        std::stable_sort(deduped_sequence.begin(), deduped_sequence.end(),
                         [](const BandRef& left, const BandRef& right) {
                             return left.frame < right.frame;
                         });
    }
    // ---- task-75 Phase B：BandSpan → plan_pages → 按 CutPage 逐页 render ----
    const auto estimate_band_height = [&](const BandRef& ref) -> int {
        const FrameBands& frame = frames[ref.frame];
        const SystemBand& band = frame.bands[ref.band];
        const int source_height = images[static_cast<std::size_t>(ref.frame)].height;
        int out_y0 = std::max(0, band.y0 - band_extra_top(source_height));
        if (ref.prepend_frame >= 0 && band.first_line > 0) {
            out_y0 = std::max(out_y0, band.first_line - 6);
        }
        int out_y1 = std::min(source_height, band.y1 + band_extra_bottom(source_height));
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
        int height = out_y1 - (ref.merging() ? std::max(0, ref.merge_skip) : out_y0);
        if (height <= 0) {
            return 0;
        }
        const bool has_prepend = ref.prepend_frame >= 0 &&
                                 ref.prepend_y1 > ref.prepend_y0 &&
                                 static_cast<std::size_t>(ref.prepend_frame) < images.size();
        if (has_prepend) {
            height += ref.prepend_y1 - ref.prepend_y0;
        } else if (ref.merging() &&
                   static_cast<std::size_t>(ref.merge_frame) < images.size()) {
            height += ref.merge_prefix_y1 - ref.merge_prefix_y0;
        }
        return std::max(0, height);
    };
    std::vector<BandSpan> spans;
    std::vector<std::size_t> span_band_indices;
    for (std::size_t index = 0; index < deduped_sequence.size(); ++index) {
        const int height = estimate_band_height(deduped_sequence[index]);
        if (height <= 0) {
            continue;
        }
        BandSpan span;
        span.source_frame = deduped_sequence[index].frame;
        span.y0 = 0;
        span.y1 = height;
        span.height = height;
        span.is_merged = !deduped_sequence[index].merged_from.empty();
        span.content_key = std::to_string(deduped_sequence[index].frame) + ":" +
                           std::to_string(deduped_sequence[index].band);
        spans.push_back(std::move(span));
        span_band_indices.push_back(index);
    }
    CutPolicy cut_policy;
    cut_policy.ordered_pages = options.stitch_domain == StitchDomain::kOrderedSequence;
    cut_policy.preserve_input_pages = options.preserve_input_pages;
    cut_policy.max_page_height = max_stitch_height;
    cut_policy.band_gap_px = kBandGapPx;
    cut_policy.legacy_pack_by_height =
        !options.preserve_input_pages || options.stitch_domain != StitchDomain::kOrderedSequence;
    std::vector<CutPage> cut_pages = plan_pages(spans, cut_policy);
    if (cut_pages.empty() && !spans.empty()) {
        PurifyWarning warning;
        warning.code = "cut_plan_fallback";
        warning.message = "cut plan invalid (single band > max_page_height or bad span); "
                          "falling back to incremental page flush";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
        for (const BandRef& ref : deduped_sequence) {
            append_band(ref, frames[ref.frame], /*allow_page_break=*/true);
        }
        flush_page();
    } else {
        for (std::size_t page_index = 0; page_index < cut_pages.size(); ++page_index) {
            const CutPage& cut_page = cut_pages[page_index];
            if (page.image.height > 0) {
                flush_page();
            }
            page.cut_page_index = static_cast<int>(page_index);
            page.cut_first_band = static_cast<int>(cut_page.first_band);
            page.cut_last_band = static_cast<int>(cut_page.last_band);
            page.cut_max_page_height = max_stitch_height;
            page.cut_preserve_input_pages =
                cut_policy.preserve_input_pages && !cut_policy.legacy_pack_by_height;
            for (std::size_t slot = cut_page.first_band; slot <= cut_page.last_band; ++slot) {
                const std::size_t sequence_index = span_band_indices[slot];
                append_band(deduped_sequence[sequence_index],
                            frames[deduped_sequence[sequence_index].frame],
                            /*allow_page_break=*/false);
            }
        }
        flush_page();
    }
    if (out.pages.empty()) {
        PurifyWarning warning;
        warning.code = "system_stitch_failed";
        warning.message = "system stitching produced no page";
        out.warnings.push_back(std::move(warning));
    }
    return out;
}

StitchOutput stitch_systems(std::span<const common::Image> images,
                            std::span<const Mask> masks, const PurifyOptions& options) {
    // 输入域显式声明（M4）：不再按文件名/帧数/顺序检测猜路径。
    if (options.stitch_domain == StitchDomain::kVideoRow) {
        return stitch_systems_rows(images, masks, options);
    }
    // scan / ordered_sequence 都走旧顺序拼接（P/S 与已按捕获顺序的 V 截图）。
    return stitch_systems_ordered(images, masks, options);
}
}  // namespace aiaomr::purify::detail
