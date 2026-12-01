// V 视频截图：system 行按行首印刷小节号排序（缺号插值/全缺号保持原序/同号 stable）。
#include <algorithm>
#include <cstddef>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../../internal/row_order.hpp"

namespace detail = aiaomr::skeleton::detail;

namespace {

std::vector<detail::SystemPlanKey> make_plans(const std::vector<int>& printed) {
    std::vector<detail::SystemPlanKey> plans;
    plans.reserve(printed.size());
    for (std::size_t index = 0; index < printed.size(); ++index) {
        detail::SystemPlanKey plan;
        plan.first_printed = printed[index];
        plan.original_index = static_cast<int>(index);
        plans.push_back(plan);
    }
    return plans;
}

// 返回形如 {sort_key, first_printed} 的序列，便于断言排序键而不只是顺序。
std::vector<int> sorted_keys(const std::vector<detail::SystemPlanKey>& plans,
                             const std::vector<int>& order) {
    std::vector<int> keys;
    keys.reserve(order.size());
    for (const int index : order) {
        keys.push_back(plans[static_cast<std::size_t>(index)].sort_key);
    }
    return keys;
}

}  // namespace

TEST_CASE("skeleton 行排序：印刷号乱序按号升序 stable", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> plans = make_plans({17, 10, 11, 18});
    const std::vector<int> order = detail::sort_system_plans(plans);
    CHECK(order == std::vector<int>{1, 2, 0, 3});
    CHECK(sorted_keys(plans, order) == std::vector<int>{10, 11, 17, 18});
}

TEST_CASE("skeleton 行排序：缺号行按位置线性插值", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> plans = make_plans({10, 0, 0, 13});
    const std::vector<int> order = detail::sort_system_plans(plans);
    // 10 -> 11, 12 -> 13：原顺序已是新顺序。
    CHECK(order == std::vector<int>{0, 1, 2, 3});
    CHECK(sorted_keys(plans, order) == std::vector<int>{10, 11, 12, 13});
}

TEST_CASE("skeleton 行排序：首/尾缺号按最近已知号外推", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> leading = make_plans({0, 0, 20});
    const std::vector<int> leading_order = detail::sort_system_plans(leading);
    CHECK(leading_order == std::vector<int>{0, 1, 2});
    CHECK(sorted_keys(leading, leading_order) == std::vector<int>{18, 19, 20});

    std::vector<detail::SystemPlanKey> trailing = make_plans({7, 0, 0});
    const std::vector<int> trailing_order = detail::sort_system_plans(trailing);
    CHECK(trailing_order == std::vector<int>{0, 1, 2});
    CHECK(sorted_keys(trailing, trailing_order) == std::vector<int>{7, 8, 9});
}

TEST_CASE("skeleton 行排序：全部缺号保持原顺序", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> plans = make_plans({0, 0, 0, 0});
    const std::vector<int> order = detail::sort_system_plans(plans);
    CHECK(order == std::vector<int>{0, 1, 2, 3});
    CHECK(sorted_keys(plans, order) == std::vector<int>{0, 1, 2, 3});
}

TEST_CASE("skeleton 行排序：同号 stable（原相对顺序不变）", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> plans = make_plans({5, 5, 4, 5});
    const std::vector<int> order = detail::sort_system_plans(plans);
    // 4 提到最前；三个 5 保持原相对顺序 0,1,3。
    CHECK(order == std::vector<int>{2, 0, 1, 3});
    CHECK(sorted_keys(plans, order) == std::vector<int>{4, 5, 5, 5});
}

TEST_CASE("skeleton 行排序：乱序 + 缺号混合", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> plans = make_plans({17, 0, 10, 0, 11});
    const std::vector<int> order = detail::sort_system_plans(plans);
    // 已知 17@0、10@2、11@4；17 与 10 之间的缺号插值 = 17 + (10-17)*1/2 = 14；
    // 10 与 11 之间的缺号插值 = 10 + (11-10)*1/2 = 10（整数截断，与 10 同键 stable）。
    CHECK(sorted_keys(plans, order) == std::vector<int>{10, 10, 11, 14, 17});
    CHECK(order == std::vector<int>{2, 3, 4, 1, 0});
}
