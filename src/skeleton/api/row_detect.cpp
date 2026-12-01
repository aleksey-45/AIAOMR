#include "internal.hpp"
#include "../internal/row_order.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 行模式兜底与 V 行排序：横线 run 的容错等距线组检测（允许杂线插队）、缺号行插值排序、
// 印刷号误读过滤。纯几何/纯数值，不依赖页面级状态，单测直接注入 LineRun/SystemPlanKey。

namespace aiaomr::skeleton::detail {

std::vector<int> sort_system_plans(std::vector<SystemPlanKey>& plans) {
    const int count = static_cast<int>(plans.size());
    std::vector<int> order(static_cast<std::size_t>(count));
    std::iota(order.begin(), order.end(), 0);
    if (count < 2) {
        if (count == 1) {
            plans[0].sort_key = plans[0].first_printed;
        }
        return order;
    }
    std::vector<int> known;
    known.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        if (plans[static_cast<std::size_t>(index)].first_printed > 0) {
            known.push_back(index);
        }
    }
    if (known.empty()) {
        // 全缺号：保持原顺序（sort_key 用 original_index，保证排序键与顺序一致）。
        for (int index = 0; index < count; ++index) {
            plans[static_cast<std::size_t>(index)].sort_key =
                plans[static_cast<std::size_t>(index)].original_index;
        }
        std::stable_sort(order.begin(), order.end(), [&plans](int left, int right) {
            if (plans[static_cast<std::size_t>(left)].sort_key !=
                plans[static_cast<std::size_t>(right)].sort_key) {
                return plans[static_cast<std::size_t>(left)].sort_key <
                       plans[static_cast<std::size_t>(right)].sort_key;
            }
            return plans[static_cast<std::size_t>(left)].original_index <
                   plans[static_cast<std::size_t>(right)].original_index;
        });
        return order;
    }
    for (int index = 0; index < count; ++index) {
        SystemPlanKey& plan = plans[static_cast<std::size_t>(index)];
        if (plan.first_printed > 0) {
            plan.sort_key = plan.first_printed;
            continue;
        }
        const auto next_it = std::upper_bound(known.begin(), known.end(), index);
        const bool have_prev = next_it != known.begin();
        const bool have_next = next_it != known.end();
        if (have_prev && have_next) {
            const int prev = *(next_it - 1);
            const int next = *next_it;
            const int prev_value = plans[static_cast<std::size_t>(prev)].first_printed;
            const int next_value = plans[static_cast<std::size_t>(next)].first_printed;
            // 整数线性插值；C++ 整数除法向零截断，正/负斜率都保持单调不跳。
            plan.sort_key = prev_value + (next_value - prev_value) * (index - prev) / (next - prev);
        } else if (have_prev) {
            const int prev = *(next_it - 1);
            plan.sort_key = plans[static_cast<std::size_t>(prev)].first_printed + (index - prev);
        } else {
            const int next = *next_it;
            plan.sort_key = plans[static_cast<std::size_t>(next)].first_printed - (next - index);
        }
    }
    std::stable_sort(order.begin(), order.end(), [&plans](int left, int right) {
        if (plans[static_cast<std::size_t>(left)].sort_key !=
            plans[static_cast<std::size_t>(right)].sort_key) {
            return plans[static_cast<std::size_t>(left)].sort_key <
                   plans[static_cast<std::size_t>(right)].sort_key;
        }
        return plans[static_cast<std::size_t>(left)].original_index <
               plans[static_cast<std::size_t>(right)].original_index;
    });
    return order;
}

namespace {

int bit_count(std::uint32_t value) {
    int count = 0;
    while (value != 0) {
        value &= value - 1;
        ++count;
    }
    return count;
}

int median_int(std::vector<int> values) {
    if (values.empty()) {
        return 0;
    }
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

struct UniformGroup {
    std::vector<std::size_t> indices; // runs 下标（升序）
    double spacing{0.0};
    double deviation{0.0}; // 最大相对间距偏差
};

// 在 [start,end) 的至多 count+2 条连续 run 里枚举 count 条等距线（允许 1–2 条杂线插队），
// 返回间距最均匀的一组。视频页缝残留的 UI 横条会插进等距线组，连续窗口算法会整组失败。
std::optional<UniformGroup> best_uniform_group(const std::vector<LineRun>& runs, std::size_t start,
                                               std::size_t end, int count, double min_spacing,
                                               double tolerance) {
    if (count < 2 || start >= end || static_cast<std::size_t>(count) > end - start) {
        return std::nullopt;
    }
    const std::size_t window = std::min(end - start, static_cast<std::size_t>(count) + 2);
    const std::uint32_t limit = 1u << static_cast<unsigned>(window);
    std::optional<UniformGroup> best;
    for (std::uint32_t mask = 1; mask < limit; ++mask) {
        if (bit_count(mask) != count) {
            continue;
        }
        UniformGroup group;
        group.indices.reserve(static_cast<std::size_t>(count));
        std::vector<int> gaps;
        gaps.reserve(static_cast<std::size_t>(count) - 1);
        for (std::size_t bit = 0; bit < window; ++bit) {
            if ((mask & (1u << bit)) != 0) {
                group.indices.push_back(start + bit);
            }
        }
        for (std::size_t i = 1; i < group.indices.size(); ++i) {
            gaps.push_back(runs[group.indices[i]].row() - runs[group.indices[i - 1]].row());
        }
        const int median = median_int(gaps);
        if (median <= 0 || static_cast<double>(median) < min_spacing) {
            continue;
        }
        double deviation = 0.0;
        bool uniform = true;
        for (const int gap : gaps) {
            const double relative =
                std::abs(static_cast<double>(gap) - median) / static_cast<double>(median);
            deviation = std::max(deviation, relative);
            if (relative > tolerance) {
                uniform = false;
                break;
            }
        }
        if (!uniform) {
            continue;
        }
        if (!best.has_value() || deviation < best->deviation) {
            group.spacing = static_cast<double>(median);
            group.deviation = deviation;
            best = std::move(group);
        }
    }
    return best;
}

} // namespace

std::optional<SystemCore> detect_spurious_tolerant_row(const Gray& gray,
                                                       const std::vector<LineRun>& runs,
                                                       int page_index, int gap_top, int gap_bottom,
                                                       double cut,
                                                       const SkeletonThresholds& thresholds) {
    if (gray.empty() || runs.empty() || gap_bottom - gap_top < 3) {
        return std::nullopt;
    }
    std::size_t begin = 0;
    while (begin < runs.size() && runs[begin].row() < gap_top) {
        ++begin;
    }
    std::size_t end = begin;
    while (end < runs.size() && runs[end].row() <= gap_bottom) {
        ++end;
    }
    const int staff_lines = std::max(2, kStaffLineCount);
    const double tolerance = thresholds.lines.line_spacing_tol;
    // staff：5 连（窗口最多 7 条）。间距下限 4px 只是防串行；实际由线位运行长度与
    // TAB 组配对的几何闸保证。
    constexpr double kMinStaffSpacingPx = 4.0;
    // 全页行墨迹跨度只依赖 (gray, cut)，放在候选循环外算一次。
    const std::vector<int> extents = ink_extents(gray, cut);
    for (std::size_t staff_start = begin;
         staff_start + static_cast<std::size_t>(staff_lines) <= end; ++staff_start) {
        const std::optional<UniformGroup> staff = best_uniform_group(
            runs, staff_start, end, staff_lines, kMinStaffSpacingPx, std::max(tolerance, 0.55));
        if (!staff.has_value()) {
            continue;
        }
        const int staff_top = runs[staff->indices.front()].row();
        const int staff_bottom = runs[staff->indices.back()].row();
        // TAB：staff 下方 2–6 根等距线；允许 staff 与 TAB 之间再插 1–2 条杂线。
        for (std::size_t tab_begin = staff->indices.back() + 1; tab_begin < end; ++tab_begin) {
            const double gap = static_cast<double>(runs[tab_begin].row() - staff_bottom);
            if (gap > thresholds.lines.tab_gap_max_deg * staff->spacing) {
                break;
            }
            for (const int count : {4, 5, 6}) {
                const std::optional<UniformGroup> tab = best_uniform_group(
                    runs, tab_begin, end, count,
                    thresholds.lines.tab_spacing_ratio * staff->spacing, tolerance);
                if (!tab.has_value()) {
                    continue;
                }
                const int tab_top = runs[tab->indices.front()].row();
                const double tab_gap = static_cast<double>(tab_top - staff_bottom);
                if (tab_gap < thresholds.lines.tab_gap_min_deg * staff->spacing ||
                    tab_gap > thresholds.lines.tab_gap_max_deg * staff->spacing) {
                    continue;
                }
                // 宽度闸：真谱线横跨页面（取 staff 首行与 TAB 首行的墨迹跨度）。
                const int min_width = std::max(20, static_cast<int>(gray.width * 0.10));
                const int staff_row = runs[staff->indices.front()].row();
                const int tab_row = runs[tab->indices.front()].row();
                if (staff_row < 0 || staff_row >= static_cast<int>(extents.size()) || tab_row < 0 ||
                    tab_row >= static_cast<int>(extents.size()) ||
                    extents[static_cast<std::size_t>(staff_row)] < min_width ||
                    extents[static_cast<std::size_t>(tab_row)] < min_width) {
                    continue;
                }
                SystemCore system;
                system.page = page_index;
                system.deg = static_cast<float>(staff->spacing);
                SystemRow staff_row_model;
                staff_row_model.kind = RowKind::kStaff;
                for (const std::size_t index : staff->indices) {
                    staff_row_model.lines.push_back(static_cast<float>(runs[index].row()));
                }
                SystemRow tab_row_model;
                tab_row_model.kind = RowKind::kTab;
                for (const std::size_t index : tab->indices) {
                    tab_row_model.lines.push_back(static_cast<float>(runs[index].row()));
                }
                system.staff_lines = staff_row_model.lines;
                system.tab_lines = tab_row_model.lines;
                system.rows.push_back(std::move(staff_row_model));
                system.rows.push_back(std::move(tab_row_model));
                const int margin = std::max(8, static_cast<int>(std::lround(staff->spacing * 1.5)));
                system.top = std::max(gap_top, staff_top - margin);
                system.bottom = std::min(gap_bottom, runs[tab->indices.back()].row() + margin);
                if (system.bottom <= system.top) {
                    continue;
                }
                return system;
            }
        }
    }
    return std::nullopt;
}

void filter_system_plan_keys(std::vector<SystemPlanKey>& plans,
                             const SkeletonThresholds::Printed& printed,
                             std::vector<PlanKeyWarning>& warnings) {
    if (plans.empty()) {
        return;
    }
    // 1) 全局中位数离群：行首误读成 420/470 这类远超真实范围的号 → 丢弃 key 回退插值。
    std::vector<int> known;
    for (const SystemPlanKey& plan : plans) {
        if (plan.first_printed > 0) {
            known.push_back(plan.first_printed);
        }
    }
    if (known.empty()) {
        return;
    }
    std::sort(known.begin(), known.end());
    const double median = static_cast<double>(known[known.size() / 2]);
    const double max_key = std::max(1.0, printed.sort_key_median_ratio) * median;
    std::string outliers;
    for (SystemPlanKey& plan : plans) {
        if (plan.first_printed <= 0 || static_cast<double>(plan.first_printed) <= max_key) {
            continue;
        }
        if (!outliers.empty()) {
            outliers += ",";
        }
        outliers += std::to_string(plan.first_printed);
        plan.first_printed = 0;
    }
    if (!outliers.empty()) {
        warnings.push_back(
            {"printed_key_outlier", "dropped printed sort key(s) " + outliers + " > median " +
                                        std::to_string(static_cast<int>(median)) + " x " +
                                        std::to_string(printed.sort_key_median_ratio) +
                                        " (misread; row falls back to interpolation)"});
    }
    // 2) 相邻行同号：保留并按 original_index stable，只记 warning 供解释（不静默）。
    std::vector<std::pair<int, int>> duplicates; // (value, count)
    std::vector<int> values;
    for (const SystemPlanKey& plan : plans) {
        if (plan.first_printed > 0) {
            values.push_back(plan.first_printed);
        }
    }
    std::sort(values.begin(), values.end());
    for (std::size_t i = 0; i < values.size();) {
        std::size_t j = i + 1;
        while (j < values.size() && values[j] == values[i]) {
            ++j;
        }
        if (j - i > 1) {
            duplicates.emplace_back(values[i], static_cast<int>(j - i));
        }
        i = j;
    }
    for (const auto& [value, count] : duplicates) {
        warnings.push_back({"printed_key_duplicate", "printed " + std::to_string(value) +
                                                         " read on " + std::to_string(count) +
                                                         " row(s); keys kept stable"});
    }
    // 3) 号链一致性：排序后相邻已知号跳变 > 中位跳变 × 倍数时只记 warning，不动 key。
    // 行顺序本来不可知，两个已知号之间可能隔着若干缺号行（已由插值补位），硬丢弃大号会把
    // 合法段落排错；真正需要丢弃的离群号已由上面的中位数闸处理。这里保留证据供人工复核。
    const double jump_ratio = std::max(0.0, printed.sort_key_chain_jump_ratio);
    if (jump_ratio > 0.0) {
        const std::vector<int> order = sort_system_plans(plans);
        std::vector<int> sequence;
        sequence.reserve(order.size());
        for (const int index : order) {
            const int value = plans[static_cast<std::size_t>(index)].first_printed;
            if (value > 0) {
                sequence.push_back(value);
            }
        }
        std::vector<int> gaps;
        gaps.reserve(sequence.size());
        for (std::size_t i = 1; i < sequence.size(); ++i) {
            const int gap = sequence[i] - sequence[i - 1];
            if (gap > 0) {
                gaps.push_back(gap);
            }
        }
        if (!gaps.empty()) {
            const int median_gap = median_int(gaps);
            const double limit = std::max(1.0, jump_ratio * median_gap);
            int reported = 0;
            for (std::size_t i = 1; i < sequence.size() && reported < 8; ++i) {
                const int gap = sequence[i] - sequence[i - 1];
                if (static_cast<double>(gap) <= limit) {
                    continue;
                }
                warnings.push_back({"printed_key_chain_jump",
                                    "printed key " + std::to_string(sequence[i]) + " after " +
                                        std::to_string(sequence[i - 1]) + " jumps " +
                                        std::to_string(gap) + " > " +
                                        std::to_string(static_cast<int>(limit)) + " (median jump " +
                                        std::to_string(median_gap) +
                                        "); key kept, row interpolated only if unreadable"});
                ++reported;
            }
        }
    }
}

} // namespace aiaomr::skeleton::detail
