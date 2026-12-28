#include "internal.hpp"
#include "../internal/row_order.hpp"

#include <algorithm>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

// V 行排序与印刷号误读过滤（纯数值，不依赖页面/像素）。
// T4：原同文件的“行模式合并行兜底检测”（detect_spurious_tolerant_row）随 recover 一起删除。

namespace aiaomr::skeleton::detail {

namespace {

int median_int(std::vector<int> values) {
    if (values.empty()) {
        return 0;
    }
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

} // namespace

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
