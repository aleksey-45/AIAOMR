// V 行模式收尾：合并行兜底检测（容错杂线）与排序 key 合理性过滤。
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/skeleton/api.hpp"
#include "../../internal.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

constexpr uint8_t kPaper = 250;
constexpr uint8_t kInk = 60;

detail::Gray blank_page(int width, int height) {
    detail::Gray gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height),
                       kPaper);
    return gray;
}

// 2px 粗的整页宽横线：line_runs 会把它归成一个 LineRun（center=row+0.5）。
void plot_hline(detail::Gray& gray, int y) {
    for (int row = y; row <= y + 1; ++row) {
        if (row < 0 || row >= gray.height) {
            continue;
        }
        for (int x = 0; x < gray.width; ++x) {
            gray.pixels[static_cast<std::size_t>(row) * gray.width + static_cast<std::size_t>(x)] =
                kInk;
        }
    }
}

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

bool has_warning(const std::vector<detail::PlanKeyWarning>& warnings, const std::string& code) {
    return std::any_of(warnings.begin(), warnings.end(),
                       [&code](const detail::PlanKeyWarning& warning) {
                           return warning.code == code;
                       });
}

}  // namespace

TEST_CASE("skeleton 行兜底: 杂线插进 staff 线组时仍能找回完整行", "[skeleton][recover]") {
    detail::Gray gray = blank_page(400, 320);
    // staff 5 线间距 20；在 110 与 130 之间插一条视频 UI 残留横线（120）破坏连续窗口。
    for (const int y : {50, 70, 90, 110, 130}) {
        plot_hline(gray, y);
    }
    plot_hline(gray, 120);
    // TAB 4 线间距 30；staff 底线 131 → TAB 首线 171，gap=40 = 2.0×staff spacing。
    for (const int y : {170, 200, 230, 260}) {
        plot_hline(gray, y);
    }
    const std::vector<detail::LineRun> runs = detail::line_runs(gray, 128.0);
    const skeleton::SkeletonThresholds thresholds;
    const std::optional<detail::SystemCore> core =
        detail::detect_spurious_tolerant_row(gray, runs, /*page_index=*/2, 0, gray.height, 128.0,
                                             thresholds);
    REQUIRE(core.has_value());
    CHECK(core->page == 2);
    CHECK(core->staff_lines.size() == 5);
    CHECK(core->tab_lines.size() == 4);
    CHECK(core->deg == Catch::Approx(20.0));
    // 杂线（row=121）不能被当成 staff 线。
    CHECK(std::find(core->staff_lines.begin(), core->staff_lines.end(), 121.0f) ==
          core->staff_lines.end());
    CHECK(core->rows.size() == 2);
    CHECK(core->top <= 50);
    CHECK(core->bottom >= 261);
}

TEST_CASE("skeleton 行兜底: 只有 staff 没有 TAB 时不猜行", "[skeleton][recover]") {
    detail::Gray gray = blank_page(400, 320);
    for (const int y : {50, 70, 90, 110, 130}) {
        plot_hline(gray, y);
    }
    const std::vector<detail::LineRun> runs = detail::line_runs(gray, 128.0);
    const skeleton::SkeletonThresholds thresholds;
    CHECK_FALSE(detail::detect_spurious_tolerant_row(gray, runs, 0, 0, gray.height, 128.0,
                                                     thresholds)
                    .has_value());
}

TEST_CASE("skeleton key 过滤: 远超中位数的误读号被丢弃并 warning", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> plans = make_plans({4, 10, 16, 420, 470});
    std::vector<detail::PlanKeyWarning> warnings;
    detail::filter_system_plan_keys(plans, skeleton::SkeletonThresholds{}.printed, warnings);
    CHECK(plans[0].first_printed == 4);
    CHECK(plans[1].first_printed == 10);
    CHECK(plans[2].first_printed == 16);
    CHECK(plans[3].first_printed == 0);
    CHECK(plans[4].first_printed == 0);
    CHECK(has_warning(warnings, "printed_key_outlier"));
}

TEST_CASE("skeleton key 过滤: 相邻同号保留并记 duplicate warning", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> plans = make_plans({70, 82, 82, 90});
    std::vector<detail::PlanKeyWarning> warnings;
    detail::filter_system_plan_keys(plans, skeleton::SkeletonThresholds{}.printed, warnings);
    CHECK(plans[1].first_printed == 82);
    CHECK(plans[2].first_printed == 82);
    CHECK(has_warning(warnings, "printed_key_duplicate"));
}

TEST_CASE("skeleton key 过滤: 排序后相邻号跳变过大时记 warning 但不硬丢 key",
          "[skeleton][sort]") {
    // 30/34/38 连续；80 与 38 跳变 42 > 中位跳变 4 × 6。行序本来不可知（中间可能隔着缺号
    // 行），硬丢合法大号会排错段落，所以只记 warning 供复核，key 保留。
    std::vector<detail::SystemPlanKey> plans = make_plans({30, 34, 38, 80});
    std::vector<detail::PlanKeyWarning> warnings;
    detail::filter_system_plan_keys(plans, skeleton::SkeletonThresholds{}.printed, warnings);
    CHECK(plans[3].first_printed == 80);
    CHECK(has_warning(warnings, "printed_key_chain_jump"));
}

TEST_CASE("skeleton key 过滤: 正常号链/全缺号不产生 warning", "[skeleton][sort]") {
    std::vector<detail::SystemPlanKey> normal = make_plans({4, 10, 16, 20, 0, 26});
    std::vector<detail::PlanKeyWarning> normal_warnings;
    detail::filter_system_plan_keys(normal, skeleton::SkeletonThresholds{}.printed,
                                    normal_warnings);
    CHECK(normal_warnings.empty());

    std::vector<detail::SystemPlanKey> missing = make_plans({0, 0, 0});
    std::vector<detail::PlanKeyWarning> missing_warnings;
    detail::filter_system_plan_keys(missing, skeleton::SkeletonThresholds{}.printed,
                                    missing_warnings);
    CHECK(missing_warnings.empty());
}
