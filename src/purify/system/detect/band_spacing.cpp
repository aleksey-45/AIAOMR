#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../internal/system_band.hpp"
#include "../detect.hpp"

namespace aiaomr::purify::detail {

// 估 staff 线距 s：对相邻中心差做直方图，取“计数足够的最小差值”作为基准，
// 再取 [base, ratio×base] 内全部 gap 的中位数，吸收 13/14 交替的真实线距。
// 每个系统 staff 块贡献 4 个等距 gap、TAB 块 3 个；staff→TAB 与系统间距计数少且更大，
// TAB 弦距（≈1.5s）比 staff 线距大，所以基准落在 staff 线距上。
// 退化（单个短块、计数都不够）时取全部 gap 的中位数。
int estimate_line_spacing(std::span<const int> centers, const SystemDetectParams& params) {
    if (centers.size() < 2) {
        return 0;
    }
    std::vector<int> gaps;
    gaps.reserve(centers.size() - 1);
    std::map<int, int> histogram;
    for (std::size_t index = 1; index < centers.size(); ++index) {
        const int gap = centers[index] - centers[index - 1];
        if (gap <= 0) {
            continue;
        }
        gaps.push_back(gap);
        ++histogram[gap];
    }
    if (gaps.empty()) {
        return 0;
    }
    int base = 0;
    for (const auto& [gap, count] : histogram) {
        if (count >= params.min_spacing_gap_count) {
            base = gap;
            break;
        }
    }
    if (base <= 0) {
        // 行心取整/缩放会带来抖动：同一线距会被拆成 23/24/25 等相邻值，精确计数的 base 随之落空。
        // 按相对容差并组：相邻 gap 差 <= ceil(5% × 前一 gap)（实测 kletka/staff_gallery/old_man 的
        // 线心抖动 ≤1px、相对 ≤5%；staff(1.0s) 与 TAB(1.5s)/系统间距差 ≥33%，不会被并组）。
        // 旧实现写死 ±1px；缩放后 2px 抖动会漏并组。仅在精确计数落空时启用，正常页 base 不变。
        constexpr double kSpacingGapToleranceRatio = 0.05;
        std::vector<std::pair<int, int>> gap_counts(histogram.begin(), histogram.end());
        std::size_t group_begin = 0;
        while (group_begin < gap_counts.size()) {
            std::size_t group_end = group_begin;
            long long group_count = gap_counts[group_begin].second;
            while (group_end + 1 < gap_counts.size()) {
                const int previous_gap = gap_counts[group_end].first;
                const int tolerance = static_cast<int>(
                    std::ceil(kSpacingGapToleranceRatio * static_cast<double>(previous_gap)));
                if (gap_counts[group_end + 1].first - previous_gap > tolerance) {
                    break;
                }
                ++group_end;
                group_count += gap_counts[group_end].second;
            }
            if (group_count >= params.min_spacing_gap_count) {
                // 用组内最小 gap 作 base，后面的 [base, 1.35×base] 才能把组内全部抖动值纳入中位。
                base = gap_counts[group_begin].first;
                break;
            }
            group_begin = group_end + 1;
        }
    }
    if (base <= 0) {
        std::sort(gaps.begin(), gaps.end());
        const std::size_t middle = gaps.size() / 2;
        if (gaps.size() % 2 == 1) {
            return gaps[middle];
        }
        return (gaps[middle - 1] + gaps[middle]) / 2;
    }
    std::vector<int> cluster;
    for (const int gap : gaps) {
        if (gap >= base && static_cast<double>(gap) <= params.spacing_cluster_upper_ratio * base) {
            cluster.push_back(gap);
        }
    }
    std::sort(cluster.begin(), cluster.end());
    const std::size_t middle = cluster.size() / 2;
    if (cluster.size() % 2 == 1) {
        return cluster[middle];
    }
    return (cluster[middle - 1] + cluster[middle]) / 2;
}

// 线中心序列相邻间距的中位数；少于 2 根线返回 0（无法判型）。
double median_spacing(std::span<const int> centers) {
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
    return static_cast<double>(gaps[middle - 1] + gaps[middle]) / 2.0;
}

// 块的“类型”由自身等距程度判断：staff 线距≈s，TAB 弦距≈1.5s。
// 拼接页上 staff→TAB 的绝对间距会随帧缩放漂移，用块内比例判型比固定 gap 稳。
BlockKind classify_block(double median_gap, int spacing, const SystemDetectParams& params) {
    if (spacing <= 0) {
        return BlockKind::kOther;
    }
    const double ratio = median_gap / static_cast<double>(spacing);
    if (std::abs(ratio - 1.0) <= params.block_kind_tolerance) {
        return BlockKind::kStaff;
    }
    if (std::abs(ratio - params.tab_spacing_ratio) <= params.block_kind_tolerance) {
        return BlockKind::kTab;
    }
    return BlockKind::kOther;
}

// 结构判定路径的线块：保留 1 行块（缺弦 TAB 会被切成“2 行 + 1 行”），后面再拼回去。
std::vector<TypedBlock> raw_typed_blocks(std::span<const int> centers, int block_gap, int spacing,
                                         const SystemDetectParams& params) {
    std::vector<TypedBlock> blocks;
    if (centers.empty()) {
        return blocks;
    }
    TypedBlock current;
    current.centers.push_back(centers.front());
    const auto finish = [&]() {
        current.kind = classify_block(median_spacing(current.centers), spacing, params);
        blocks.push_back(std::move(current));
        current = TypedBlock{};
    };
    for (std::size_t index = 1; index < centers.size(); ++index) {
        const int y = centers[index];
        if (y - current.end() <= block_gap) {
            current.centers.push_back(y);
        } else {
            finish();
            current.centers.push_back(y);
        }
    }
    finish();
    return blocks;
}

// staff 只有 5 根谱线。块内若在端点混入一条与相邻线间距明显更大的线（梁边/UI 边/加线），
// 会被 block_gap=2.2s 并成 6 线“staff”，下游按 6 线算 deg/音高就整体错位
// （hanabi contrast 的 y=7 杂线就是如此）。仅当行数 >5 且端点间距 >1.6×中位线距时从该端剔除；
// 正常 5 线块、缺线块不动。
namespace {

void trim_staff_block_outliers(TypedBlock& block) {
    while (block.kind == BlockKind::kStaff && block.lines() > 5) {
        const double median_gap = median_spacing(block.centers);
        if (median_gap <= 0.0) {
            return;
        }
        const double leading_gap = static_cast<double>(block.centers[1] - block.centers[0]);
        const double trailing_gap =
            static_cast<double>(block.centers.back() - block.centers[block.centers.size() - 2]);
        const double outlier = 1.6 * median_gap;
        if (leading_gap > outlier && leading_gap >= trailing_gap) {
            block.centers.erase(block.centers.begin());
            continue;
        }
        if (trailing_gap > outlier) {
            block.centers.pop_back();
            continue;
        }
        return;
    }
}

} // namespace

// 缺弦切开的单线块并回相邻 tab 块；相邻 tab 块间距 ≤ tab_merge×s 时合并成一块。
std::vector<TypedBlock> build_typed_blocks(std::span<const int> centers, int spacing,
                                           const SystemDetectParams& params) {
    std::vector<TypedBlock> blocks = raw_typed_blocks(
        centers, static_cast<int>(std::lround(params.block_gap_line_spacings * spacing)), spacing,
        params);
    if (blocks.empty()) {
        return blocks;
    }
    for (TypedBlock& block : blocks) {
        trim_staff_block_outliers(block);
    }
    // 页内已有完整 5 线 staff 时，用它的中位线距作基准：4 线等距块若比 staff 线距大 >1.25×，
    // 是 TAB 弦距而不是 staff（全局 s 被杂线/噪声拉偏时，35px/29.5 会落在 staff 容差内，
    // 把 TAB 判成 staff；kletka contrast/screenshot 因此多切系统）。真正的缺线 staff 线距不变。
    std::vector<double> full_staff_spacings;
    for (const TypedBlock& block : blocks) {
        if (block.kind == BlockKind::kStaff && block.lines() == 5) {
            full_staff_spacings.push_back(median_spacing(block.centers));
        }
    }
    if (!full_staff_spacings.empty()) {
        std::sort(full_staff_spacings.begin(), full_staff_spacings.end());
        const double staff_spacing = full_staff_spacings[full_staff_spacings.size() / 2];
        if (staff_spacing > 0.0) {
            for (TypedBlock& block : blocks) {
                if (block.kind == BlockKind::kStaff && block.lines() == 4 &&
                    median_spacing(block.centers) > 1.25 * staff_spacing) {
                    block.kind = BlockKind::kTab;
                }
            }
        }
    }
    // TAB-only 页：整页既没有 tab 型块、也没有 ≥staff_evidence_min_lines 的 staff 候选时，
    // 4 线等距块按 TAB 处理（TAB 谱 4 根弦；与截断到 4 线的 staff 无法再区分）。
    const bool has_tab = std::any_of(blocks.begin(), blocks.end(), [](const TypedBlock& block) {
        return block.kind == BlockKind::kTab;
    });
    const bool has_full_staff =
        std::any_of(blocks.begin(), blocks.end(), [&params](const TypedBlock& block) {
            return block.kind == BlockKind::kStaff &&
                   block.lines() >= params.staff_evidence_min_lines;
        });
    if (!has_tab && !has_full_staff) {
        for (TypedBlock& block : blocks) {
            if (block.kind == BlockKind::kStaff && block.lines() <= 4) {
                block.kind = BlockKind::kTab;
            }
        }
    }
    const double merge_gap = params.tab_merge_line_spacings * spacing;
    std::vector<TypedBlock> merged;
    merged.reserve(blocks.size());
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        TypedBlock& block = blocks[index];
        if (block.kind == BlockKind::kOther && block.lines() == 1) {
            // 缺一根弦时 TAB 会裂成 2+1：单线块并到前一个 tab 块或后一个 tab 块。
            if (!merged.empty() && merged.back().kind == BlockKind::kTab &&
                static_cast<double>(block.begin() - merged.back().end()) <= merge_gap) {
                merged.back().centers.push_back(block.begin());
                continue;
            }
            if (index + 1 < blocks.size() && blocks[index + 1].kind == BlockKind::kTab &&
                static_cast<double>(blocks[index + 1].begin() - block.end()) <= merge_gap) {
                blocks[index + 1].centers.insert(blocks[index + 1].centers.begin(), block.begin());
                continue;
            }
            continue; // 孤立 1 行残线丢弃
        }
        if (!merged.empty() && block.kind == BlockKind::kTab &&
            merged.back().kind == BlockKind::kTab &&
            static_cast<double>(block.begin() - merged.back().end()) <= merge_gap) {
            merged.back().centers.insert(merged.back().centers.end(), block.centers.begin(),
                                         block.centers.end());
            continue;
        }
        merged.push_back(std::move(block));
    }
    return merged;
}

// 结构判定路径的带：staff 块 + 可选 tab 块（TAB-only 带只有 tab 块）。
std::optional<SystemBand> make_typed_band(const GrayImage& gray, const TypedBlock* staff,
                                          const TypedBlock* tab, const BandMargins& margins,
                                          const SystemDetectParams& params, int spacing) {
    if (staff == nullptr && tab == nullptr) {
        return std::nullopt;
    }
    int top = std::numeric_limits<int>::max();
    int bottom = 0;
    if (staff != nullptr) {
        top = std::min(top, staff->begin());
        bottom = std::max(bottom, staff->end());
    }
    if (tab != nullptr) {
        top = std::min(top, tab->begin());
        bottom = std::max(bottom, tab->end());
    }
    SystemBand band;
    band.y0 = std::max(0, top - margins.top);
    band.y1 = std::min(gray.height, bottom + margins.bottom);
    band.first_line = top;
    band.staff_lines = staff != nullptr ? staff->lines() : 0;
    band.tab_lines = tab != nullptr ? tab->lines() : 0;
    if (staff != nullptr) {
        band.first_line_centers = staff->centers;
    }
    if (tab != nullptr) {
        band.second_line_centers = tab->centers;
    }
    const int min_band_height =
        std::max(params.min_band_height, static_cast<int>(std::lround(1.5 * spacing)));
    if (band.y1 - band.y0 < min_band_height) {
        return std::nullopt;
    }
    accumulate_band_ink(band, gray);
    return band;
}

} // namespace aiaomr::purify::detail
