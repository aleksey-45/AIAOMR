#include "aiaomr/skeleton/api.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "internal.hpp"
#include "../internal/row_order.hpp"

// skeleton 编排：按页/系统检测结构，逐格出裁片（measure_cell.cpp），最后收口 meta。
// 页级收集在 page.cpp，V 行兜底在 recover.cpp，单行处理在 system_plan.cpp，
// UI 伪小节清理在 ui_barline.cpp，收口 meta 在 finalize.cpp；序列化在 json.cpp，
// 结构记号落表与拍号传播在 marks.cpp。
// 系统顺序（M7）：有序页输入默认按输入页序逐页处理（每页内保持检测顺序），不再按类
// （video_scale）全局重排；只有显式 options.system_sort_printed=true（旧滚动视频 legacy）
// 才跨页收集并按行首印刷号排序。

namespace aiaomr::skeleton {

void add_warning(SkeletonResult& result, std::string code, std::string message,
                 std::optional<common::Rect> where) {
    result.warnings.push_back({std::move(code), std::move(message), where});
}

Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options) {
    SkeletonResult result;
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: purified set has no pages");
    }
    if (options.string_count_hint > 0) {
        result.meta.string_count = options.string_count_hint;
    }
    int system_index = 0;
    int measure_index = 0;
    int expected_printed = 0; // 印刷号链：上一格 printed + 该格展开小节数
    // 输入尺度归一化/容忍行恢复只对 V 截图域启用；P/S 扫描页保留原尺度与原行检测。
    const bool v_domain = set.report.cls == purify::PurifyClass::kV;
    bool polish_warned = false;
    detail::TargetState targets; // T15：跨 system 目标轨/staff 与轨道形状一致性
    std::vector<detail::HeaderRef> headers;
    // 系统内换调/换谱号/换拍号字形：用于补 meta.clef_changes/key_changes。
    std::vector<SignatureGlyph> mid_measure_glyphs;
    // 系统排序策略显式化（M7）：不再由类（video_scale）驱动。有序页输入默认按页序处理，
    // 仅当显式开启 system_sort_printed（旧滚动视频 legacy）才跨页按印刷号全局排序。
    const bool sort_systems = options.system_sort_printed;
    std::vector<detail::SystemPlan> plans;                           // V：跨页全部行；P/S：单页临时
    std::vector<detail::PageRuntime> page_runtime(set.pages.size()); // V：跨页保留灰度
    for (std::size_t page_index = 0; page_index < set.pages.size(); ++page_index) {
        if (page_index >= static_cast<std::size_t>(std::max(1, options.max_pages))) {
            // 不静默截断：超过页上限直接失败，调用方必须显式调大 max_pages。
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: input pages " + std::to_string(set.pages.size()) +
                                          " exceed max_pages=" + std::to_string(options.max_pages));
        }
        const purify::PurifiedPage& page = set.pages[page_index];
        detail::PageRuntime runtime;
        runtime.page = &page;
        runtime.page_index = static_cast<int>(page_index);
        runtime.gray = detail::to_gray(page.image);
        if (runtime.gray.empty()) {
            // M7：页被跳过时用显式 page_dropped（带 page_index/原因），不再只留给
            // page_invalid 这类泛化 warning；上层可统计丢页数并升级为 degraded。
            add_warning(result, "page_dropped",
                        "page " + std::to_string(page_index) + " dropped: no decodable image");
            continue;
        }
        // 净化页已按内容框裁掉白边：页面坐标即内容区，整页就是检测边界。
        runtime.content = common::Rect{0, 0, runtime.gray.width, runtime.gray.height};
        // 视频页常带光照/半透明 UI 留下的亮度渐变：先归一化纸底，再算页级阈值，
        // 否则同一页里亮区的淡笔画会整体落到阈值之上（左半页 255、右半页 211 之类）。
        // 融合入口共享页级直方图扫描：纸底均匀的页 1 遍、需归一化的页 2 遍。
        runtime.cut = detail::flatten_and_adaptive_cut(runtime.gray);
        std::vector<detail::ConsumedSystem> systems =
            detail::collect_page_systems(page, static_cast<int>(page_index), runtime.content,
                                         runtime.gray, runtime.cut, options, polish_warned, result);
        if (!sort_systems) {
            // P/S 原路径：本页按原顺序直接处理，邻接边界取本页相邻行（与旧行为一致）。
            // ordered V 页没有 system_origins；若 purify 已给出本页 systems，仍对页内大空隙做
            // 不依赖 origins 的容错行检测，避免短页/放大后漏掉完整 system。
            // 只对横向 row 页启用；P 纵向页保持原路径，避免在 P 的系统间留白误检。
            if (v_domain) {
                detail::recover_uncovered_rows(runtime, systems, options, result, false);
            }
            std::vector<detail::SystemPlan> page_plans;
            page_plans.reserve(systems.size());
            for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
                detail::SystemPlan plan;
                plan.page_index = static_cast<int>(page_index);
                plan.page_pos = system_pos;
                plan.consumed = std::move(systems[system_pos]);
                page_plans.push_back(std::move(plan));
            }
            for (std::size_t system_pos = 0; system_pos < page_plans.size(); ++system_pos) {
                const int neighbor_top =
                    system_pos > 0 ? page_plans[system_pos - 1].consumed.core.bottom : 0;
                const int neighbor_bottom = system_pos + 1 < page_plans.size()
                                                ? page_plans[system_pos + 1].consumed.core.top
                                                : runtime.gray.height;
                if (auto processed = detail::process_system_plan(
                        page_plans[system_pos], runtime, neighbor_top, neighbor_bottom, options,
                        result, headers, mid_measure_glyphs, targets, system_index, measure_index,
                        expected_printed);
                    !processed) {
                    return processed.error();
                }
            }
            continue;
        }
        // V：本页灰度留着，稍后跨页排序后再处理；行模式合并行先兜底补回。
        detail::recover_uncovered_rows(runtime, systems, options, result);
        page_runtime[page_index] = std::move(runtime);
        for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
            detail::SystemPlan plan;
            plan.page_index = static_cast<int>(page_index);
            plan.page_pos = system_pos;
            plan.consumed = std::move(systems[system_pos]);
            plan.original_index = static_cast<int>(plans.size());
            plans.push_back(std::move(plan));
        }
    }
    if (sort_systems && !plans.empty()) {
        // 收集阶段先算好每行小节框与号链（排序 key = 行首第一个 >0 印刷号）。
        std::vector<detail::SystemPlanKey> keys;
        keys.reserve(plans.size());
        for (detail::SystemPlan& plan : plans) {
            const detail::PageRuntime& page =
                page_runtime[static_cast<std::size_t>(plan.page_index)];
            const detail::SystemHeader header = detail::detect_system_header(
                page.gray, plan.consumed.core, page.cut, options.thresholds);
            detail::ensure_plan_boxes(plan, page, options, result, header);
            detail::ensure_plan_printed(plan, page, options, result, &header);
            detail::SystemPlanKey key;
            key.first_printed = plan.first_printed;
            key.original_index = plan.original_index;
            keys.push_back(key);
        }
        // 误读号过滤：行首 printed 直接当排序 key，420/470 这类离群值会把行排到最后。
        std::vector<detail::PlanKeyWarning> key_warnings;
        detail::filter_system_plan_keys(keys, options.thresholds.printed, key_warnings);
        for (const detail::PlanKeyWarning& warning : key_warnings) {
            add_warning(result, warning.code, warning.message, std::nullopt);
        }
        for (std::size_t index = 0; index < plans.size(); ++index) {
            plans[index].first_printed = keys[index].first_printed;
        }
        const std::vector<int> order = detail::sort_system_plans(keys);
        if (order.size() != plans.size()) {
            // 防御：排序必须返回全部行的排列；否则退回收集顺序处理。
            add_warning(result, "systems_reorder_failed",
                        "system plan sort returned partial order; original order kept",
                        std::nullopt);
        }
        bool reordered = false;
        for (std::size_t position = 0; position < order.size(); ++position) {
            if (order[position] != static_cast<int>(position)) {
                reordered = true;
                break;
            }
        }
        if (reordered) {
            add_warning(result, "systems_reordered", detail::reorder_summary(order), std::nullopt);
        }
        for (std::size_t position = 0; position < order.size(); ++position) {
            detail::SystemPlan& plan = plans[static_cast<std::size_t>(order[position])];
            detail::PageRuntime& page = page_runtime[static_cast<std::size_t>(plan.page_index)];
            // 邻接行只在本行自己的页内且原顺序相邻时才作为上下硬边界；否则退回 0/页高，
            // 避免用另一页/隔行的 band 切内容。
            int neighbor_top = 0;
            int neighbor_bottom = page.gray.height;
            if (position > 0) {
                const detail::SystemPlan& prev =
                    plans[static_cast<std::size_t>(order[position - 1])];
                if (prev.page_index == plan.page_index && prev.page_pos + 1 == plan.page_pos) {
                    neighbor_top = prev.consumed.core.bottom;
                }
            }
            if (position + 1 < order.size()) {
                const detail::SystemPlan& next =
                    plans[static_cast<std::size_t>(order[position + 1])];
                if (next.page_index == plan.page_index && next.page_pos == plan.page_pos + 1) {
                    neighbor_bottom = next.consumed.core.top;
                }
            }
            if (auto processed = detail::process_system_plan(
                    plan, page, neighbor_top, neighbor_bottom, options, result, headers,
                    mid_measure_glyphs, targets, system_index, measure_index, expected_printed);
                !processed) {
                return processed.error();
            }
        }
    }
    if (result.meta.systems.empty()) {
        std::string detail = "skeleton: no system found on any page";
        for (const SkeletonWarning& warning : result.warnings) {
            detail += "; " + warning.code + ": " + warning.message;
        }
        return common::make_error(common::ErrorCode::kSkeletonFailed, std::move(detail));
    }
    if (result.measures.empty()) {
        // 不静默失败：把已收集的根因 warning（如整页 TAB-only 的 tab_only_unsupported）拼进
        // 错误消息，否则调用方只能看到泛化的 no measure crop produced。
        std::string detail = "skeleton: no measure crop produced";
        for (const SkeletonWarning& warning : result.warnings) {
            detail += "; " + warning.code + ": " + warning.message;
        }
        return common::make_error(common::ErrorCode::kSkeletonFailed, std::move(detail));
    }
    detail::normalize_barlines(result);
    detail::propagate_time_signatures(result, headers);
    detail::finalize_meta(result, headers);
    detail::apply_signature_meta_changes(result, mid_measure_glyphs);
    detail::propagate_effective_meta(result, mid_measure_glyphs);
    return result;
}

} // namespace aiaomr::skeleton
