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
// 页窗口（K）：SkeletonSession 逐窗口处理，整曲 result 只留数据（MeasureCrop 无像素），
// 窗口像素由 take_window 交给调用方；收尾 5 个 pass 只在 finish 带 warning 跑一次，
// 窗口间用 refresh_derived_meta 静默刷新派生 meta（拍号/生效谱号调号），保证窗口内
// staff/measure 读到的字段与整批一致。

namespace aiaomr::skeleton {

void add_warning(SkeletonResult& result, std::string code, std::string message,
                 std::optional<common::Rect> where) {
    result.warnings.push_back({std::move(code), std::move(message), where});
}

namespace {

// 单页检测：页级灰度/阈值/行收集与 V 行兜底。page_index 为全局页下标。
std::vector<detail::ConsumedSystem> collect_page(const purify::PurifiedPage& page, int page_index,
                                                 detail::PageRuntime& runtime,
                                                 const SkeletonOptions& options, bool v_domain,
                                                 bool sort_systems, bool& polish_warned,
                                                 SkeletonResult& result) {
    runtime.page = &page;
    runtime.page_index = page_index;
    runtime.gray = detail::to_gray(page.image);
    if (runtime.gray.empty()) {
        // M7：页被跳过时用显式 page_dropped（带 page_index/原因），不再只留给
        // page_invalid 这类泛化 warning；上层可统计丢页数并升级为 degraded。
        add_warning(result, "page_dropped",
                    "page " + std::to_string(page_index) + " dropped: no decodable image");
        return {};
    }
    // 净化页已按内容框裁掉白边：页面坐标即内容区，整页就是检测边界。
    runtime.content = common::Rect{0, 0, runtime.gray.width, runtime.gray.height};
    // 视频页常带光照/半透明 UI 留下的亮度渐变：先归一化纸底，再算页级阈值，
    // 否则同一页里亮区的淡笔画会整体落到阈值之上（左半页 255、右半页 211 之类）。
    // 融合入口共享页级直方图扫描：纸底均匀的页 1 遍、需归一化的页 2 遍。
    runtime.cut = detail::flatten_and_adaptive_cut(runtime.gray);
    std::vector<detail::ConsumedSystem> systems =
        detail::collect_page_systems(page, page_index, runtime.content, runtime.gray, runtime.cut,
                                     options, polish_warned, result);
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

    // 处理一段连续页；sort_systems 时必须是唯一一次（整批）append。
    common::Result<void> append_window(std::span<const purify::PurifiedPage> pages,
                                       int page_index_offset) {
        if (options.window_pages < 0 || options.window_pages > 4) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: window_pages must be 0..4");
        }
        if (pages.empty()) {
            return {};
        }
        if (sort_systems) {
            if (sort_started || !pending_images.empty() || window_measures_begin != 0) {
                return common::make_error(common::ErrorCode::kSkeletonFailed,
                                          "skeleton: system_sort_printed requires a single "
                                          "all-pages window");
            }
            sort_started = true;
            return append_sorted_window(pages, page_index_offset);
        }
        for (std::size_t local = 0; local < pages.size(); ++local) {
            const int page_index = page_index_offset + static_cast<int>(local);
            if (page_index >= std::max(1, options.max_pages)) {
                // 不静默截断：超过页上限直接失败，调用方必须显式调大 max_pages。
                return common::make_error(
                    common::ErrorCode::kSkeletonFailed,
                    "skeleton: page index " + std::to_string(page_index) +
                        " exceeds max_pages=" + std::to_string(options.max_pages));
            }
            detail::PageRuntime runtime;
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
        if (pages_seen == 0) {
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
    common::Result<void> append_sorted_window(std::span<const purify::PurifiedPage> pages,
                                              int page_index_offset) {
        std::vector<detail::SystemPlan> plans; // V：跨页全部行
        std::vector<detail::PageRuntime> page_runtime(pages.size());
        for (std::size_t local = 0; local < pages.size(); ++local) {
            const int page_index = page_index_offset + static_cast<int>(local);
            if (page_index >= std::max(1, options.max_pages)) {
                return common::make_error(
                    common::ErrorCode::kSkeletonFailed,
                    "skeleton: page index " + std::to_string(page_index) +
                        " exceeds max_pages=" + std::to_string(options.max_pages));
            }
            detail::PageRuntime runtime;
            std::vector<detail::ConsumedSystem> systems =
                collect_page(pages[local], page_index, runtime, options, v_domain, sort_systems,
                             polish_warned, result);
            page_runtime[local] = std::move(runtime);
            for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
                detail::SystemPlan plan;
                plan.page_index = page_index;
                plan.page_pos = system_pos;
                plan.consumed = std::move(systems[system_pos]);
                plan.original_index = static_cast<int>(plans.size());
                plans.push_back(std::move(plan));
            }
            pages_seen += 1;
        }
        if (!plans.empty()) {
            // 收集阶段先算好每行小节框与号链（排序 key = 行首第一个 >0 印刷号）。
            std::vector<detail::SystemPlanKey> keys;
            keys.reserve(plans.size());
            for (detail::SystemPlan& plan : plans) {
                const detail::PageRuntime& page =
                    page_runtime[static_cast<std::size_t>(plan.page_index - page_index_offset)];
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
                detail::PageRuntime& page =
                    page_runtime[static_cast<std::size_t>(plan.page_index - page_index_offset)];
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

    SkeletonOptions options;
    SkeletonResult result;
    bool v_domain{false};
    bool sort_systems{false};
    int system_index{0};
    int measure_index{0};
    int expected_printed{0}; // 印刷号链：上一格 printed + 该格展开小节数
    bool polish_warned{false};
    detail::TargetState targets; // T15：跨 system 目标轨/staff 与轨道形状一致性
    std::vector<detail::HeaderRef> headers;
    // 系统内换调/换谱号/换拍号字形：用于补 meta.clef_changes/key_changes。
    std::vector<SignatureGlyph> mid_measure_glyphs;
    std::vector<std::vector<detail::SystemRowEvidence>> system_evidence;
    std::vector<MeasureCropImages> pending_images;
    std::size_t window_measures_begin{0};
    std::size_t pages_seen{0};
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

Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options_in) {
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: purified set has no pages");
    }
    if (options_in.window_pages < 0 || options_in.window_pages > 4) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: window_pages must be 0..4");
    }
    SkeletonOptions options = options_in;
    options.input_class = set.report.cls;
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
