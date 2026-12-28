#include "aiaomr/skeleton/api.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "internal.hpp"
#include "../internal/row_order.hpp"

// skeleton 编排：逐系统出裁片，最后收口 meta。
// 输入两条路（T2）：
// - 系统级（主路径）：PurifiedSystem.frame 系统条按完整虚拟页分组 → 由同页全部条带重建
//   临时页级灰度（页级 flatten/cut 与旧页路径一致）→ 每个 SystemRuntime 页坐标窗口；
//   裁片 RGB/UI mask 仍只来自系统条；不做页级 recover_uncovered_rows。
// - 页级（迁移期兼容）：PurifiedPage 整页 → SystemRuntime（origin=0）；保留 V 行兜底 recover。
// 页级收集在 page.cpp，V 行兜底在 recover.cpp，单行处理在 system_plan.cpp，UI 伪小节清理在
// ui_barline.cpp，收口 meta 在 finalize.cpp；序列化在 json.cpp，结构记号落表与拍号传播在
// marks.cpp。
// 系统顺序（M7）：有序输入默认按输入顺序处理；只有显式 options.system_sort_printed=true
// 才跨页收集并按行首印刷号排序（整批一次追加）。
// 页窗口（K）：SkeletonSession 逐窗口处理，整曲 result 只留数据（MeasureCrop 无像素）；
// 收尾 5 个 pass 只在 finish 带 warning 跑一次，窗口间用 refresh_derived_meta 静默刷新。

namespace aiaomr::skeleton {

void add_warning(SkeletonResult& result, std::string code, std::string message,
                 std::optional<common::Rect> where) {
    result.warnings.push_back({std::move(code), std::move(message), where});
}

namespace {

// 迁移期页路径运行时：整页灰度/图像/mask，虚拟页坐标 origin=0。
bool prepare_page_runtime(const purify::PurifiedPage& page, int page_index,
                          detail::SystemRuntime& runtime, SkeletonResult& result) {
    runtime.page = &page;
    runtime.page_index = page_index;
    runtime.gray = detail::to_gray(page.image);
    if (runtime.gray.empty()) {
        // M7：页被跳过时用显式 page_dropped（带 page_index/原因），不再只留给
        // page_invalid 这类泛化 warning；上层可统计丢页数并升级为 degraded。
        add_warning(result, "page_dropped",
                    "page " + std::to_string(page_index) + " dropped: no decodable image");
        return false;
    }
    // 净化页已按内容框裁掉白边：页面坐标即内容区，整页就是检测边界。
    runtime.content = common::Rect{0, 0, runtime.gray.width, runtime.gray.height};
    // 视频页常带光照/半透明 UI 留下的亮度渐变：先归一化纸底，再算页级阈值。
    runtime.cut = detail::flatten_and_adaptive_cut(runtime.gray);
    runtime.image = detail::RgbView{&page.image, 0, 0, runtime.gray.width};
    runtime.mask = detail::MaskView{&page.mask, 0};
    return true;
}

// 系统条缺少 page_height 时的后备：条底/band 底/下一系统 band 顶的最大值（虚拟页坐标）。
int system_page_height(const purify::PurifiedSystem& item) {
    if (item.frame.page_height > 0) {
        return item.frame.page_height;
    }
    return std::max({item.frame.page_rect.y + item.frame.page_rect.height, item.system.band.y1(),
                     item.frame.neighbor_bottom});
}

int system_page_width(const purify::PurifiedSystem& item) {
    if (item.frame.page_width > 0) {
        return item.frame.page_width;
    }
    return item.frame.page_rect.x + item.frame.page_rect.width;
}

// 一个虚拟页在本次系统窗口内的完整系统组（按输入顺序连续；begin/end 为 systems 下标）。
struct PageGroup {
    int page_index{0};
    std::size_t begin{0};
    std::size_t end{0};
};

// 系统条分页校验：每个虚拟页的全部系统条必须在同一次 append_window 中按页升序连续给出
// （T3 的 --window-systems 窗口不拆页；build_skeleton(span) 也按页分组）。整页重建页级灰度
// 依赖完整页：首条 neighbor_top=0、末条 neighbor_bottom=page_height、相邻条 band/neighbor
// 连续；不完整或乱序显式报错，不按条带级 cut 静默降级。
common::Result<std::vector<PageGroup>>
group_complete_pages(std::span<const purify::PurifiedSystem> systems) {
    std::vector<PageGroup> groups;
    std::size_t begin = 0;
    while (begin < systems.size()) {
        const int page = systems[begin].system.page;
        std::size_t end = begin + 1;
        while (end < systems.size() && systems[end].system.page == page) {
            ++end;
        }
        if (end < systems.size() && systems[end].system.page < page) {
            return common::make_error(
                common::ErrorCode::kSkeletonFailed,
                "skeleton: systems must be supplied in ascending virtual page order");
        }
        const int page_width = system_page_width(systems[begin]);
        const int page_height = system_page_height(systems[begin]);
        bool complete = systems[begin].frame.neighbor_top == 0 &&
                        systems[end - 1].frame.neighbor_bottom == page_height;
        for (std::size_t i = begin; complete && i < end; ++i) {
            const purify::PurifiedSystem& item = systems[i];
            if (system_page_width(item) != page_width || system_page_height(item) != page_height) {
                complete = false;
                break;
            }
            if (i > begin) {
                const purify::PurifiedSystem& prev = systems[i - 1];
                if (item.frame.neighbor_top != prev.system.band.y1() ||
                    prev.frame.neighbor_bottom != item.system.band.y) {
                    complete = false;
                }
            }
        }
        if (!complete) {
            return common::make_error(
                common::ErrorCode::kSkeletonFailed,
                "skeleton: append_window requires complete systems of each virtual page; page " +
                    std::to_string(page) +
                    " is incomplete (pass all systems of the page together)");
        }
        groups.push_back(PageGroup{page, begin, end});
        begin = end;
    }
    return groups;
}

// 页级灰度窗口重建（T2 follow-up）：只重建灰度（不保留页 RGB/mask）。T1 系统条覆盖整页且
// 重叠区一致，把同页全部系统条灰度拼回临时整页 Gray，再做页级 flatten_and_adaptive_cut，
// 然后按 page_rect 裁出每个系统的页坐标灰度窗口。这样系统路径的 tile/纸底/cut 与旧页路径
// 逐字节一致，且不依赖窗口大小；裁片 RGB/UI mask 仍只用系统条自己的 frame。
common::Result<void> build_page_runtimes(std::span<const purify::PurifiedSystem> group,
                                         int page_width, int page_height,
                                         std::vector<detail::SystemRuntime>& runtimes) {
    const int page_index = group.front().system.page;
    detail::Gray page_gray;
    page_gray.width = page_width;
    page_gray.height = page_height;
    page_gray.origin_y = 0;
    page_gray.pixels.assign(static_cast<std::size_t>(page_width) * page_height, 255);
    std::vector<uint8_t> covered(static_cast<std::size_t>(page_height), 0);
    for (const purify::PurifiedSystem& item : group) {
        const common::Rect& rect = item.frame.page_rect;
        if (item.frame.image.empty() || item.frame.image.width != page_width ||
            item.frame.image.height != rect.height || rect.x != 0 || rect.width != page_width ||
            rect.y < 0 || rect.y + rect.height > page_height) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: page " + std::to_string(page_index) +
                                          " system frame image/page_rect invalid");
        }
        const detail::Gray strip = detail::to_gray(item.frame.image);
        if (strip.empty() || strip.width != page_width || strip.height != rect.height) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: page " + std::to_string(page_index) +
                                          " system frame has no decodable image");
        }
        for (int sy = 0; sy < rect.height; ++sy) {
            const int py = rect.y + sy;
            std::copy(strip.pixels.begin() + static_cast<std::ptrdiff_t>(sy) * page_width,
                      strip.pixels.begin() + static_cast<std::ptrdiff_t>(sy + 1) * page_width,
                      page_gray.pixels.begin() + static_cast<std::ptrdiff_t>(py) * page_width);
            covered[static_cast<std::size_t>(py)] = 1;
        }
    }
    for (int y = 0; y < page_height; ++y) {
        if (covered[static_cast<std::size_t>(y)] == 0) {
            return common::make_error(
                common::ErrorCode::kSkeletonFailed,
                "skeleton: system frames for page " + std::to_string(page_index) +
                    " do not cover the virtual page; pass complete systems of the page");
        }
    }
    const double page_cut = detail::flatten_and_adaptive_cut(page_gray);
    runtimes.resize(group.size());
    for (std::size_t i = 0; i < group.size(); ++i) {
        const purify::PurifiedSystem& item = group[i];
        const common::Rect& rect = item.frame.page_rect;
        detail::SystemRuntime& runtime = runtimes[i];
        runtime.page = nullptr;
        runtime.page_index = page_index;
        runtime.gray.width = page_width;
        runtime.gray.height = page_height;
        runtime.gray.origin_y = rect.y;
        runtime.gray.pixels.resize(static_cast<std::size_t>(page_width) * rect.height);
        for (int sy = 0; sy < rect.height; ++sy) {
            const int py = rect.y + sy;
            std::copy(page_gray.pixels.begin() + static_cast<std::ptrdiff_t>(py) * page_width,
                      page_gray.pixels.begin() + static_cast<std::ptrdiff_t>(py + 1) * page_width,
                      runtime.gray.pixels.begin() + static_cast<std::ptrdiff_t>(sy) * page_width);
        }
        runtime.content = common::Rect{0, 0, page_width, page_height};
        runtime.cut = page_cut;
        runtime.image = detail::RgbView{&item.frame.image, rect.x, rect.y, page_width};
        runtime.mask = detail::MaskView{&item.frame.mask, rect.y};
    }
    return {};
}

// 单页收集（页路径）：整页运行时 + purify systems；V 域按旧规则做行兜底。
std::vector<detail::ConsumedSystem> collect_page(const purify::PurifiedPage& page, int page_index,
                                                 detail::SystemRuntime& runtime,
                                                 const SkeletonOptions& options, bool v_domain,
                                                 bool sort_systems, bool& polish_warned,
                                                 SkeletonResult& result) {
    if (!prepare_page_runtime(page, page_index, runtime, result)) {
        return {};
    }
    std::vector<detail::ConsumedSystem> systems =
        detail::collect_page_systems(page, page_index, runtime, options, polish_warned, result);
    if (sort_systems) {
        // V：本页灰度留着，稍后跨页排序后再处理；行模式合并行先兜底补回。
        detail::recover_uncovered_rows(runtime, systems, options, result);
    } else if (v_domain) {
        // 有序 V 页没有 system_origins；若 purify 已给出本页 systems，仍对页内大空隙做
        // 不依赖 origins 的容错行检测，避免短页/放大后漏掉完整 system。
        // 只对横向 row 页启用；P 纵向页保持原路径，避免在 P 的系统间留白误检。
        detail::recover_uncovered_rows(runtime, systems, options, result, false);
    }
    return systems;
}

} // namespace

struct SkeletonSession::Impl {
    explicit Impl(const SkeletonOptions& options_in) : options(options_in) {
        if (options.string_count_hint > 0) {
            result.meta.string_count = options.string_count_hint;
        }
        v_domain = options.input_class == purify::PurifyClass::kV;
        sort_systems = options.system_sort_printed;
    }

    // 迁移期页入口：处理一段连续页；sort_systems 时必须是唯一一次（整批）append。
    common::Result<void> append_window(std::span<const purify::PurifiedPage> pages,
                                       int page_index_offset) {
        if (system_mode) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: cannot mix purified pages and purified systems");
        }
        page_mode = true;
        if (auto checked = check_window_options(); !checked) {
            return checked.error();
        }
        if (pages.empty()) {
            return {};
        }
        if (sort_systems) {
            if (!can_start_sort()) {
                return common::make_error(common::ErrorCode::kSkeletonFailed,
                                          "skeleton: system_sort_printed requires a single "
                                          "all-pages window");
            }
            sort_started = true;
            return append_sorted_pages(pages, page_index_offset);
        }
        for (std::size_t local = 0; local < pages.size(); ++local) {
            const int page_index = page_index_offset + static_cast<int>(local);
            if (auto checked = check_page_index(page_index); !checked) {
                return checked.error();
            }
            detail::SystemRuntime runtime;
            std::vector<detail::ConsumedSystem> systems =
                collect_page(pages[local], page_index, runtime, options, v_domain, sort_systems,
                             polish_warned, result);
            std::vector<detail::SystemPlan> page_plans;
            page_plans.reserve(systems.size());
            for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
                detail::SystemPlan plan;
                plan.page_index = page_index;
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
                        result, headers, mid_measure_glyphs, pending_images, targets, system_index,
                        measure_index, expected_printed);
                    !processed) {
                    return processed.error();
                }
            }
            pages_seen += 1;
        }
        detail::refresh_derived_meta(result, headers, mid_measure_glyphs, system_evidence);
        return {};
    }

    // 系统级入口（T2 主路径）：按系统条处理；虚拟页号直接取 system.system.page。
    // 每次 append 必须给出每个虚拟页的完整系统组（按页升序、页内连续，窗口不拆页）：页级
    // 灰度由同页系统条重建并做页级 flatten_and_adaptive_cut，保证与旧页路径逐字节一致；
    // 不完整/乱序页显式返回 E_SKELETON_FAILED（不静默退回条带级 cut）。返回后不保留任何
    // frame.image/mask 引用；system_sort_printed（整批排序）必须在同一次 append 传入全部条带。
    common::Result<void> append_window(std::span<const purify::PurifiedSystem> systems) {
        if (page_mode) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: cannot mix purified pages and purified systems");
        }
        system_mode = true;
        if (auto checked = check_window_options(); !checked) {
            return checked.error();
        }
        if (systems.empty()) {
            return {};
        }
        auto grouped = group_complete_pages(systems);
        if (!grouped) {
            return grouped.error();
        }
        systems_seen += systems.size();
        if (sort_systems) {
            if (!can_start_sort()) {
                return common::make_error(common::ErrorCode::kSkeletonFailed,
                                          "skeleton: system_sort_printed requires a single "
                                          "all-systems window");
            }
            sort_started = true;
            return append_sorted_systems(systems, grouped.value());
        }
        for (const PageGroup& group : grouped.value()) {
            const int page_index = group.page_index;
            if (page_index <= last_page_seen_) {
                return common::make_error(
                    common::ErrorCode::kSkeletonFailed,
                    "skeleton: systems must be supplied in ascending virtual page order");
            }
            if (auto checked = check_page_index(page_index); !checked) {
                return checked.error();
            }
            const int page_width = system_page_width(systems[group.begin]);
            const int page_height = system_page_height(systems[group.begin]);
            std::vector<detail::SystemRuntime> runtimes;
            if (auto built =
                    build_page_runtimes(systems.subspan(group.begin, group.end - group.begin),
                                        page_width, page_height, runtimes);
                !built) {
                return built.error();
            }
            last_page_seen_ = page_index;
            pages_seen += 1;
            for (std::size_t i = group.begin; i < group.end; ++i) {
                const std::size_t local = i - group.begin;
                detail::SystemRuntime& runtime = runtimes[local];
                detail::ConsumedSystem consumed = detail::consume_purified_system(
                    systems[i], runtime, options, polish_warned, layout_conflict_page, result);
                detail::SystemPlan plan;
                plan.page_index = page_index;
                plan.page_pos = local;
                plan.consumed = std::move(consumed);
                const int neighbor_top = local == 0 ? 0 : systems[i - 1].system.band.y1();
                const int neighbor_bottom =
                    i + 1 == group.end ? page_height : systems[i + 1].system.band.y;
                if (auto processed = detail::process_system_plan(
                        plan, runtime, neighbor_top, neighbor_bottom, options, result, headers,
                        mid_measure_glyphs, pending_images, targets, system_index, measure_index,
                        expected_printed);
                    !processed) {
                    return processed.error();
                }
            }
        }
        detail::refresh_derived_meta(result, headers, mid_measure_glyphs, system_evidence);
        return {};
    }

    common::Result<MeasureCropWindow> take_window() {
        MeasureCropWindow window;
        const std::size_t count = result.measures.size() - window_measures_begin;
        window.measures.reserve(count);
        for (std::size_t index = window_measures_begin; index < result.measures.size(); ++index) {
            window.measures.push_back(result.measures[index]);
        }
        window.images = std::move(pending_images);
        pending_images.clear();
        window_measures_begin = result.measures.size();
        return window;
    }

    common::Result<void> finish() {
        if (system_mode) {
            if (systems_seen == 0) {
                return common::make_error(common::ErrorCode::kSkeletonFailed,
                                          "skeleton: no purified systems provided");
            }
        } else if (pages_seen == 0) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: purified set has no pages");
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
        // 规范化只在此处做一次；窗口期的静默刷新不产出 warning（否则重复）。
        detail::normalize_barlines(result);
        detail::propagate_time_signatures(result, headers, true);
        detail::finalize_meta(result, headers, true);
        detail::apply_signature_meta_changes(result, mid_measure_glyphs);
        detail::capture_system_evidence(result, system_evidence);
        detail::restore_system_evidence(result, system_evidence);
        detail::propagate_effective_meta(result, mid_measure_glyphs);
        return {};
    }

    const SkeletonResult& result_ref() const {
        return result;
    }

    SkeletonResult take_result() {
        return std::move(result);
    }

  private:
    common::Result<void> check_window_options() const {
        if (options.window_pages < 0 || options.window_pages > 4) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: window_pages must be 0..4");
        }
        return {};
    }

    common::Result<void> check_page_index(int page_index) const {
        if (page_index >= std::max(1, options.max_pages)) {
            // 不静默截断：超过页上限直接失败，调用方必须显式调大 max_pages。
            return common::make_error(
                common::ErrorCode::kSkeletonFailed,
                "skeleton: page index " + std::to_string(page_index) +
                    " exceeds max_pages=" + std::to_string(options.max_pages));
        }
        return {};
    }

    bool can_start_sort() const {
        return !sort_started && pending_images.empty() && window_measures_begin == 0;
    }

    // 排序路径共用：按行首印刷号排序后处理 plans；runtimes 以 plan.runtime_index 索引。
    // 邻接行只在本行自己的页内且原顺序相邻时才作为上下硬边界；否则退回 0/页高。
    common::Result<void> process_sorted_plans(std::vector<detail::SystemPlan>& plans,
                                              std::vector<detail::SystemRuntime>& runtimes) {
        if (!plans.empty()) {
            std::vector<detail::SystemPlanKey> keys;
            keys.reserve(plans.size());
            for (detail::SystemPlan& plan : plans) {
                detail::SystemRuntime& page = runtimes[plan.runtime_index];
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
                add_warning(result, "systems_reordered", detail::reorder_summary(order),
                            std::nullopt);
            }
            for (std::size_t position = 0; position < order.size(); ++position) {
                detail::SystemPlan& plan = plans[static_cast<std::size_t>(order[position])];
                detail::SystemRuntime& page = runtimes[plan.runtime_index];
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
                        mid_measure_glyphs, pending_images, targets, system_index, measure_index,
                        expected_printed);
                    !processed) {
                    return processed.error();
                }
            }
        }
        detail::refresh_derived_meta(result, headers, mid_measure_glyphs, system_evidence);
        return {};
    }

    // 迁移期页入口的排序路径：整批页先收集，再按印刷号排序。
    common::Result<void> append_sorted_pages(std::span<const purify::PurifiedPage> pages,
                                             int page_index_offset) {
        std::vector<detail::SystemPlan> plans;
        std::vector<detail::SystemRuntime> runtimes;
        for (std::size_t local = 0; local < pages.size(); ++local) {
            const int page_index = page_index_offset + static_cast<int>(local);
            if (auto checked = check_page_index(page_index); !checked) {
                return checked.error();
            }
            detail::SystemRuntime runtime;
            std::vector<detail::ConsumedSystem> systems =
                collect_page(pages[local], page_index, runtime, options, v_domain, sort_systems,
                             polish_warned, result);
            const std::size_t runtime_index = runtimes.size();
            runtimes.push_back(std::move(runtime));
            for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
                detail::SystemPlan plan;
                plan.page_index = page_index;
                plan.page_pos = system_pos;
                plan.consumed = std::move(systems[system_pos]);
                plan.original_index = static_cast<int>(plans.size());
                plan.runtime_index = runtime_index;
                plans.push_back(std::move(plan));
            }
            pages_seen += 1;
        }
        return process_sorted_plans(plans, runtimes);
    }

    // 系统级排序路径（V system_sort_printed）：同页完整系统组先做页级灰度重建，再按印刷号
    // 排序；不调用页级 recover。
    common::Result<void> append_sorted_systems(std::span<const purify::PurifiedSystem> systems,
                                               const std::vector<PageGroup>& groups) {
        std::vector<detail::SystemPlan> plans;
        std::vector<detail::SystemRuntime> runtimes;
        for (const PageGroup& group : groups) {
            const int page_index = group.page_index;
            if (page_index <= last_page_seen_) {
                return common::make_error(
                    common::ErrorCode::kSkeletonFailed,
                    "skeleton: systems must be supplied in ascending virtual page order");
            }
            if (auto checked = check_page_index(page_index); !checked) {
                return checked.error();
            }
            const int page_width = system_page_width(systems[group.begin]);
            const int page_height = system_page_height(systems[group.begin]);
            std::vector<detail::SystemRuntime> page_runtimes;
            if (auto built =
                    build_page_runtimes(systems.subspan(group.begin, group.end - group.begin),
                                        page_width, page_height, page_runtimes);
                !built) {
                return built.error();
            }
            last_page_seen_ = page_index;
            pages_seen += 1;
            for (std::size_t i = group.begin; i < group.end; ++i) {
                const std::size_t local = i - group.begin;
                detail::ConsumedSystem consumed =
                    detail::consume_purified_system(systems[i], page_runtimes[local], options,
                                                    polish_warned, layout_conflict_page, result);
                detail::SystemPlan plan;
                plan.page_index = page_index;
                plan.page_pos = local;
                plan.consumed = std::move(consumed);
                plan.original_index = static_cast<int>(plans.size());
                plan.runtime_index = runtimes.size();
                runtimes.push_back(std::move(page_runtimes[local]));
                plans.push_back(std::move(plan));
            }
        }
        return process_sorted_plans(plans, runtimes);
    }

    SkeletonOptions options;
    SkeletonResult result;
    bool v_domain{false};
    bool sort_systems{false};
    bool page_mode{false};
    bool system_mode{false};
    std::size_t systems_seen{0};
    int system_index{0};
    int measure_index{0};
    int expected_printed{0}; // 印刷号链：上一格 printed + 该格展开小节数
    bool polish_warned{false};
    int layout_conflict_page{-1}; // 系统路径：layout 冲突每虚拟页只告警一次
    detail::TargetState targets;  // T15：跨 system 目标轨/staff 与轨道形状一致性
    std::vector<detail::HeaderRef> headers;
    // 系统内换调/换谱号/换拍号字形：用于补 meta.clef_changes/key_changes。
    std::vector<SignatureGlyph> mid_measure_glyphs;
    std::vector<std::vector<detail::SystemRowEvidence>> system_evidence;
    std::vector<MeasureCropImages> pending_images;
    std::size_t window_measures_begin{0};
    std::size_t pages_seen{0};
    int last_page_seen_{-1}; // 系统路径：已处理的最后一个虚拟页（跨 append 校验升序）
    bool sort_started{false};
};

SkeletonSession::SkeletonSession(const SkeletonOptions& options)
    : impl_(std::make_unique<Impl>(options)) {}

SkeletonSession::~SkeletonSession() = default;
SkeletonSession::SkeletonSession(SkeletonSession&&) noexcept = default;
SkeletonSession& SkeletonSession::operator=(SkeletonSession&&) noexcept = default;

common::Result<void> SkeletonSession::append_window(std::span<const purify::PurifiedPage> pages,
                                                    int page_index_offset) {
    return impl_->append_window(pages, page_index_offset);
}

common::Result<void>
SkeletonSession::append_window(std::span<const purify::PurifiedSystem> systems) {
    return impl_->append_window(systems);
}

common::Result<MeasureCropWindow> SkeletonSession::take_window() {
    return impl_->take_window();
}

common::Result<void> SkeletonSession::finish() {
    return impl_->finish();
}

const SkeletonResult& SkeletonSession::result() const {
    return impl_->result_ref();
}

SkeletonResult SkeletonSession::take_result() {
    return impl_->take_result();
}

Result<SkeletonResult> build_skeleton(std::span<const purify::PurifiedSystem> systems,
                                      const SkeletonOptions& options_in) {
    if (options_in.window_pages < 0 || options_in.window_pages > 4) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: window_pages must be 0..4");
    }
    if (systems.empty()) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: no purified systems provided");
    }
    SkeletonOptions options = options_in;
    SkeletonSession session(options);
    // 整批排序（旧 V）必须一次交齐；否则按 window_pages 个虚拟页分窗（0=全部）。
    // 同页系统不拆窗：每窗口含完整虚拟页系统组（append_window 要求输入按虚拟页升序）。
    const int page_window = options.system_sort_printed ? 0 : options.window_pages;
    std::size_t start = 0;
    while (start < systems.size()) {
        std::size_t end = systems.size();
        if (page_window > 0) {
            int pages = 0;
            int last_page = -1;
            end = start;
            while (end < systems.size()) {
                const int page = systems[end].system.page;
                if (page != last_page) {
                    if (pages == page_window) {
                        break;
                    }
                    ++pages;
                    last_page = page;
                }
                ++end;
            }
        }
        auto appended = session.append_window(systems.subspan(start, end - start));
        if (!appended) {
            return appended.error();
        }
        start = end;
    }
    if (auto finished = session.finish(); !finished) {
        return finished.error();
    }
    return session.take_result();
}

Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options_in) {
    SkeletonOptions options = options_in;
    options.input_class = set.report.cls;
    // T2：有系统条时走系统直供路径（迁移期；旧 page 入口仅保留给 pages-only 构造/测试）。
    if (!set.systems.empty()) {
        return build_skeleton(std::span<const purify::PurifiedSystem>(set.systems), options);
    }
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: purified set has no pages");
    }
    if (options_in.window_pages < 0 || options_in.window_pages > 4) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: window_pages must be 0..4");
    }
    SkeletonSession session(options);
    // 整批排序（旧 V）必须一次交齐；否则按 window_pages 分窗（0=全部）。
    const std::size_t window = options.system_sort_printed || options.window_pages == 0
                                   ? set.pages.size()
                                   : static_cast<std::size_t>(options.window_pages);
    for (std::size_t start = 0; start < set.pages.size(); start += window) {
        const std::size_t end = std::min(start + window, set.pages.size());
        auto appended = session.append_window(
            std::span<const purify::PurifiedPage>(set.pages.data() + start, end - start),
            static_cast<int>(start));
        if (!appended) {
            return appended.error();
        }
    }
    if (auto finished = session.finish(); !finished) {
        return finished.error();
    }
    return session.take_result();
}

} // namespace aiaomr::skeleton
