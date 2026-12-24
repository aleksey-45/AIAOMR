#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../internal/system_band.hpp"
#include "../detect.hpp"

namespace aiaomr::purify::detail {

// 估 staff 线距 s：对相邻中心差做直方图，把取整/缩放抖动并组（相邻 gap 相对差 ≤5%），
// 取“组计数足够的最小 gap 组”作为基准，再取 [base, ratio×base] 内全部 gap 的中位数，
// 吸收 13/14 交替的真实线距。每个系统 staff 块贡献 4 个等距 gap、TAB 块 3 个；
// staff→TAB 与系统间距计数少且更大，TAB 弦距（≈1.5s）比 staff 线距大，所以基准落在
// staff 线距上。退化（组计数都不够）时取全部 gap 的中位数。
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
    // 行心取整/缩放会把同一线距的 gap 拆到相邻整数上（例如 19/20 各 2 次）。页内主 pass 只剩
    // 一条 full-width 5 线 staff 时（页尾短系统谱线不足 60% 页宽，不参与主 pass），这 4 个 gap
    // 会拆成 2+2；而紧随的 4 线 TAB 的 3 个 gap 可能完全相同（29/29/29）。若按“精确计数 ≥3”
    // 选 base，TAB 弦距（≈1.5s）会抢先成为 base，真 staff 块被判成 Other 丢弃（kletka
    // ±2°×0.70 的 system 16 因此少 4 小节）。故以相对容差并组作为 base 选择主路径：
    // 组内 gap 与组首差 <= ceil(5% × 组首 gap)（实测 kletka/staff_gallery/old_man 线心抖动
    // ≤1px、相对 ≤5%；staff(1.0s) 与 TAB(1.5s)/系统间距差 ≥33%，不会被并组；以组首为界避免
    // 逐级链式桥接）。取首个总计数 >= min_spacing_gap_count 的组最小 gap 作 base，后面的
    // [base, 1.35×base] 中位数才能把组内全部抖动值纳入。组计数都不够时回退全部 gap 中位。
    constexpr double kSpacingGapToleranceRatio = 0.05;
    int base = 0;
    std::vector<std::pair<int, int>> gap_counts(histogram.begin(), histogram.end());
    std::size_t group_begin = 0;
    while (group_begin < gap_counts.size()) {
        const int group_start = gap_counts[group_begin].first;
        const int group_tolerance = static_cast<int>(
            std::ceil(kSpacingGapToleranceRatio * static_cast<double>(group_start)));
        std::size_t group_end = group_begin;
        long long group_count = gap_counts[group_begin].second;
        while (group_end + 1 < gap_counts.size() &&
               gap_counts[group_end + 1].first - group_start <= group_tolerance) {
            ++group_end;
            group_count += gap_counts[group_end].second;
        }
        if (group_count >= params.min_spacing_gap_count) {
            base = group_start;
            break;
        }
        group_begin = group_end + 1;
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
// 端点规则处理不了的内部离群 gap（如噪声顶带里 2 条假线与真 5 线之间隔 46px）再按最大 gap
// 拆出近等距的 5 线一侧、丢掉另一侧零散线；正常 5 线块、缺线块、线距近均匀的真 6/7 线块不动。
// 另见 trim_endpoint_extra_lines：多横梁层的梁行紧贴谱线（行心距远小于 staff 线距）被并进
// 同一块时，在端点剔除非 staff 行簇，找回被掩掉的 5 线 staff。
namespace {

// staff 线距离群比沿用既有端点离群规则的字面量 1.6（不改数值、不新增 C4 常量）：某 gap >
// 1.6 × 块内中位线距视为混入的杂线/假线；内部 gap 仅当拆开后恰一侧为近等距 5 线时修剪。

// 一侧 5 线是否近等距：沿用离群比 1.6×该侧中位线距（不引入新阈值）。
bool staff_lines_near_uniform(std::span<const int> centers) {
    const double median_gap = median_spacing(centers);
    if (median_gap <= 0.0) {
        return false;
    }
    const double outlier = 1.6 * median_gap;
    for (std::size_t index = 1; index < centers.size(); ++index) {
        if (static_cast<double>(centers[index] - centers[index - 1]) > outlier) {
            return false;
        }
    }
    return true;
}

// 内部离群 gap：>5 行 staff 块按最大相邻间距拆成左右两段；仅当恰有一侧是近等距的 5 线
// （另一侧不是 5 线）时丢弃另一侧零散线。两侧都是/都不是 5 线时不裁（保守；真 6/7 线多谱表
// 的近均匀块最大 gap 也不超过 1.6×中位，不会被触发）。
bool trim_internal_staff_outlier(TypedBlock& block) {
    if (block.kind != BlockKind::kStaff || block.lines() <= 5) {
        return false;
    }
    const std::vector<int>& centers = block.centers;
    std::size_t cut = 0;
    int largest_gap = centers[1] - centers[0];
    for (std::size_t index = 1; index + 1 < centers.size(); ++index) {
        const int gap = centers[index + 1] - centers[index];
        if (gap > largest_gap) {
            largest_gap = gap;
            cut = index;
        }
    }
    const double median_gap = median_spacing(centers);
    if (median_gap <= 0.0 || static_cast<double>(largest_gap) <= 1.6 * median_gap) {
        return false;
    }
    const std::size_t left = cut + 1;
    const std::size_t right = centers.size() - left;
    if ((left == 5) == (right == 5)) {
        return false;
    }
    const bool keep_left = left == 5;
    const std::span<const int> kept(centers.data() + (keep_left ? 0 : left),
                                    keep_left ? left : right);
    if (!staff_lines_near_uniform(kept)) {
        return false;
    }
    if (keep_left) {
        block.centers.resize(left);
    } else {
        block.centers.erase(block.centers.begin(),
                            block.centers.begin() + static_cast<std::ptrdiff_t>(left));
    }
    return true;
}

void trim_staff_block_outliers(TypedBlock& block) {
    while (block.kind == BlockKind::kStaff && block.lines() > 5) {
        const double median_gap = median_spacing(block.centers);
        if (median_gap <= 0.0) {
            break;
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
        break;
    }
    // 端点规则未生效时再看内部离群 gap（σ15@1.40 page1 sys4：[5,15,61,85,108,133,156]，
    // 最大 gap 46 >1.6×23.5，右侧恰为近等距 5 线 → 丢左侧 [5,15]）。只执行一次：修剪后恰 5 行。
    trim_internal_staff_outlier(block);
}

// 长横梁层贴谱线：多横梁的梁行行心距远小于 staff 线距（实测梁行 7px、线距 30px），且与
// 顶/底谱线相距不超过 block_gap 而被并进同一块，形成 7 行“staff”。这种块 >6 行会被
// detect.cpp 当 oversized 单独成带，行数超过 staff 声明上限而匹配不到任何行；纯 staff 声明页
// 还因此少一个可用块、块数不能整除 K，退化为间距分组把多条系统并成一条。
// 候选 = 唯一的 5 行窗口：4 个相邻 gap 都落在 staff 线距容差内（沿用 block_kind_tolerance，
// 与 classify_block 同口径），多余行全在同一端、彼此也不是 staff 步进（两端都有梁行时
// 候选会把真谱线让给梁行，不裁），且多余行本身不是可识别的 staff/TAB 块（9 行 staff+TAB
// 粘连块保持 oversized 原样）。无候选/多候选（均匀 6 行两端皆可）都不猜。
bool trim_endpoint_extra_lines(TypedBlock& block, int spacing, const SystemDetectParams& params) {
    if (block.kind != BlockKind::kStaff || block.lines() <= kStaffLineCount || spacing <= 0) {
        return false;
    }
    const std::vector<int>& centers = block.centers;
    const std::size_t count = centers.size();
    const auto staff_step = [spacing, &params](int gap) {
        return std::abs(static_cast<double>(gap) / static_cast<double>(spacing) - 1.0) <=
               params.block_kind_tolerance;
    };
    std::size_t kept_begin = 0;
    std::size_t kept_end = 0;
    int candidates = 0;
    for (std::size_t begin = 0; begin + kStaffLineCount <= count; ++begin) {
        const std::size_t end = begin + kStaffLineCount;
        if (begin > 0 && end < count) {
            continue; // 多余行必须全在同一端
        }
        bool staff_like = true;
        for (std::size_t index = begin; index + 1 < end; ++index) {
            if (!staff_step(centers[index + 1] - centers[index])) {
                staff_like = false;
                break;
            }
        }
        if (!staff_like) {
            continue;
        }
        const bool extra_after = begin == 0;
        const std::size_t extra_begin = extra_after ? end : 0;
        const std::size_t extra_count = extra_after ? count - end : begin;
        if (extra_count >= 2) {
            const std::span<const int> extra(centers.data() + extra_begin, extra_count);
            bool tight_extra = true;
            for (std::size_t index = extra_begin; index + 1 < extra_begin + extra_count; ++index) {
                if (staff_step(centers[index + 1] - centers[index])) {
                    tight_extra = false; // 多余行里混着 staff 步进：可能是真谱线，不裁
                    break;
                }
            }
            if (!tight_extra ||
                classify_block(median_spacing(extra), spacing, params) != BlockKind::kOther) {
                continue; // 另一端是结构化 staff/TAB 块（如 staff+TAB 粘连）：保持原样
            }
        }
        kept_begin = begin;
        kept_end = end;
        ++candidates;
    }
    if (candidates != 1) {
        return false;
    }
    std::vector<int> kept(centers.begin() + static_cast<std::ptrdiff_t>(kept_begin),
                          centers.begin() + static_cast<std::ptrdiff_t>(kept_end));
    if (!staff_lines_near_uniform(kept)) {
        return false;
    }
    block.centers = std::move(kept);
    return true;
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
        trim_endpoint_extra_lines(block, spacing, params);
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

// 结构判定路径的带：N 个 staff 块 + 可选 tab 块（TAB-only 带只有 tab 块）。
std::optional<SystemBand> make_typed_band(const GrayImage& gray,
                                          std::span<const TypedBlock*> staff_blocks,
                                          const TypedBlock* tab, const BandMargins& margins,
                                          const SystemDetectParams& params, int spacing) {
    if (staff_blocks.empty() && tab == nullptr) {
        return std::nullopt;
    }
    int top = std::numeric_limits<int>::max();
    int bottom = 0;
    for (const TypedBlock* staff : staff_blocks) {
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
    band.staff_lines = staff_blocks.empty() ? 0 : staff_blocks.front()->lines();
    band.tab_lines = tab != nullptr ? tab->lines() : 0;
    for (const TypedBlock* staff : staff_blocks) {
        band.blocks.push_back(SystemBandBlock{common::RowKind::kStaff, staff->centers});
    }
    if (!staff_blocks.empty()) {
        band.first_line_centers = staff_blocks.front()->centers;
    }
    if (tab != nullptr) {
        band.blocks.push_back(SystemBandBlock{common::RowKind::kTab, tab->centers});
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
