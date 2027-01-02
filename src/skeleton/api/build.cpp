#include "aiaomr/skeleton/api.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "internal.hpp"

// skeleton 编排：逐系统出裁片，最后收口 meta。
// 输入（T4，系统直供）：PurifiedSystem.frame 系统条按完整虚拟页分组 → 由同页全部条带重建
// 页级灰度缓冲（页级 flatten/cut 与旧页路径一致）→ 各 SystemRuntime 共享页缓冲的页坐标窗口；
// 裁片 RGB/UI mask 仍只来自系统条；不做页级 recover_uncovered_rows，也不再消费 PurifiedPage
// 像素。系统收集在本文件（consume_purified_system），单行处理在 system_plan.cpp，
// UI 伪小节清理在 ui_barline.cpp，
// 收口 meta 在 finalize.cpp；序列化在 json.cpp，结构记号落表与拍号传播在 marks.cpp。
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
// 重叠区一致，把同页全部系统条灰度拼回临时整页 Gray，再做页级 flatten_and_adaptive_cut；
// flatten 后页缓冲转成共享存储，各 SystemRuntime.gray 只保存 page_rect 的页坐标窗口视图，
// 不再逐系统复制灰度。页面级 tile/纸底/cut 仍按整页像素计算，保证与旧页路径逐字节一致，
// 且不依赖窗口大小；裁片 RGB/UI mask 仍只用系统条自己的 frame。
common::Result<void> build_page_runtimes(std::span<const purify::PurifiedSystem> group,
                                         int page_width, int page_height,
                                         std::vector<detail::SystemRuntime>& runtimes) {
    const int page_index = group.front().system.page;
    detail::Gray page_gray;
    page_gray.width = page_width;
    page_gray.height = page_height;
    page_gray.origin_y = 0;
    page_gray.pixels.assign(static_cast<std::size_t>(page_width) * page_height, 255);
    std::vector<std::pair<int, int>> spans;
    spans.reserve(group.size());
    for (const purify::PurifiedSystem& item : group) {
        const common::Rect& rect = item.frame.page_rect;
        if (item.frame.image.empty() || item.frame.image.width != page_width ||
            item.frame.image.height != rect.height || rect.x != 0 || rect.width != page_width ||
            rect.y < 0 || rect.y + rect.height > page_height) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: page " + std::to_string(page_index) +
                                          " system frame image/page_rect invalid");
        }
        // 系统条是全宽、行步长等于 page_width 的页坐标窗口：灰度直接写入整页缓冲对应行，
        // 免去每条临时 strip Gray 与一次逐行拷贝。重叠行后写覆盖，与逐条拷贝结果相同。
        common::gray_pixels(item.frame.image, page_gray.pixels.data() +
                                                  static_cast<std::size_t>(rect.y) * page_width);
        spans.emplace_back(rect.y, rect.y + rect.height);
    }
    // 覆盖检查：所有条带均为全宽行段且直写页缓冲；按 y 合并区间，有缺口则整页不完整。
    std::sort(spans.begin(), spans.end());
    int covered_until = 0;
    for (const auto& [top, bottom] : spans) {
        if (top > covered_until) {
            break;
        }
        covered_until = std::max(covered_until, bottom);
        if (covered_until >= page_height) {
            break;
        }
    }
    if (covered_until < page_height) {
        return common::make_error(
            common::ErrorCode::kSkeletonFailed,
            "skeleton: system frames for page " + std::to_string(page_index) +
                " do not cover the virtual page; pass complete systems of the page");
    }
    const double page_cut = detail::flatten_and_adaptive_cut(page_gray);
    // 页级缓冲移交后由各 runtime 共享；窗口只变 origin_y/shared_rows 视图边界。
    auto shared_page = std::make_shared<std::vector<uint8_t>>(std::move(page_gray.pixels));
    runtimes.resize(group.size());
    for (std::size_t i = 0; i < group.size(); ++i) {
        const purify::PurifiedSystem& item = group[i];
        const common::Rect& rect = item.frame.page_rect;
        detail::SystemRuntime& runtime = runtimes[i];
        runtime.page_index = page_index;
        runtime.gray.width = page_width;
        runtime.gray.height = page_height;
        runtime.gray.origin_y = rect.y;
        runtime.gray.shared_page = shared_page;
        runtime.gray.shared_rows = rect.height;
        runtime.content = common::Rect{0, 0, page_width, page_height};
        runtime.cut = page_cut;
        runtime.image = detail::RgbView{&item.frame.image, rect.x, rect.y};
        runtime.mask = detail::MaskView{&item.frame.mask, rect.y};
    }
    return {};
}

// --- 系统收集（原 page.cpp）：只消费 purify systems（系统条），以及 purify 行线位的 ±2 px 墨迹精修
// --- T4：像素来自 SystemRuntime（PurifiedSystem.frame 系统条），坐标仍是虚拟 page 坐标。
using detail::ConsumedSystem;
using detail::SystemRuntime;

// 由近到远的搜索顺序：同墨量时优先保留离 purify 线位最近的行（确定性）。
constexpr std::array<int, 5> kLinePolishOffsets{0, -1, 1, -2, 2};

// 在 band 内对每条行线做 ±2 px 墨迹行精修；只改 rows[].lines，不改 band/index/deg。
// 行内没有墨迹（带内空白/裁剪异常）时保留 purify 线位并整次 build 记一次 warning。
void polish_purify_rows(detail::SystemCore& system, const common::Rect& band,
                        const common::Rect& content, const detail::Gray& gray, double cut,
                        std::vector<SkeletonWarning>& warnings, bool& warned) {
    const int x0 = std::max({content.x, band.x, 0});
    const int x1 = std::min({content.x1(), band.x1(), gray.width});
    const int y0 = std::clamp(band.y, 0, gray.height);
    const int y1 = std::clamp(band.y1(), 0, gray.height);
    bool all_ok = x1 > x0 && y1 > y0;
    for (SystemRow& row : system.rows) {
        for (float& line : row.lines) {
            const int center = static_cast<int>(std::lround(line));
            int best_y = center;
            int best_ink = -1;
            for (const int delta : kLinePolishOffsets) {
                const int y = center + delta;
                if (y < y0 || y >= y1) {
                    continue;
                }
                int ink = 0;
                for (int x = x0; x < x1; ++x) {
                    ink += gray.at(x, y) < cut ? 1 : 0;
                }
                if (ink > best_ink) {
                    best_ink = ink;
                    best_y = y;
                }
            }
            if (best_ink <= 0) {
                all_ok = false;
                continue;
            }
            line = static_cast<float>(best_y);
        }
    }
    if (!all_ok && !warned) {
        warnings.push_back(
            {"line_polish_failed", "system line polish found no ink row; purify lines kept", band});
        warned = true;
    }
}

// purify::ScoreSystem → skeleton 内部 SystemCore：band/deg/rows 直接用 purify 的结果，
// downstream（小节切分/header/号/计数）仍走 skeleton 现有逻辑，坐标是虚拟 page 坐标。
ConsumedSystem consume_score_system(const purify::ScoreSystem& score, int page_index,
                                    const SystemRuntime& runtime, const SkeletonOptions& options,
                                    bool& polish_warned, SkeletonResult& result) {
    ConsumedSystem consumed;
    consumed.shared_barlines = score.shared_barlines;
    consumed.band = score.band;
    consumed.deg_estimated = score.deg_estimated;
    consumed.merged_from = score.merged_from;
    consumed.merge_confidence = score.merge_confidence;
    detail::SystemCore& core = consumed.core;
    core.page = page_index;
    core.top = score.band.y;
    core.bottom = score.band.y1();
    core.deg = score.deg;
    for (const purify::RowLine& row : score.rows) {
        SystemRow system_row;
        system_row.kind = row.kind;
        system_row.lines = row.lines;
        // T13/T14 契约：ScoreSystem.rows 只应含 kept 行；防御性忽略误留的 kDrop。
        if (row.disposition == common::RowDisposition::kDrop) {
            continue;
        }
        consumed.row_crops.push_back(row.crop.value_or(purify::RowCrop{}));
        // T15 原始元数据：target 先保留显式 `*` 标记，由 targets.cpp 解析后覆盖为最终目标。
        system_row.track = row.track.value_or("");
        system_row.instrument = row.instrument;
        system_row.target = row.target;
        system_row.transpose_semitones = row.transpose_semitones;
        if (row.kind == RowKind::kStaff && core.staff_lines.empty()) {
            core.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && core.tab_lines.empty()) {
            core.tab_lines = row.lines;
        }
        core.rows.push_back(std::move(system_row));
    }
    if (options.polish_system_lines) {
        polish_purify_rows(core, score.band, runtime.content, runtime.gray, runtime.cut,
                           result.warnings, polish_warned);
    }
    // 精修后 rows[].lines 可能与 purify 原线位差 1–2 px；SystemCore 的 staff_lines/tab_lines
    // 必须与 rows 同步（printed 号带/小节切分都用它），否则行结构内部不一致。
    core.staff_lines.clear();
    core.tab_lines.clear();
    for (const SystemRow& row : core.rows) {
        if (row.kind == RowKind::kStaff && core.staff_lines.empty()) {
            core.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && core.tab_lines.empty()) {
            core.tab_lines = row.lines;
        }
    }
    return consumed;
}

// layout_rows 与 purify rows 不一致时每页只记一次（purify 为准）。
void warn_layout_conflict(const purify::ScoreSystem& score, const SkeletonOptions& options,
                          bool& reported, SkeletonResult& result) {
    if (options.layout_rows.empty() || reported) {
        return;
    }
    std::vector<RowKind> purified_kinds;
    purified_kinds.reserve(score.rows.size());
    for (const purify::RowLine& row : score.rows) {
        purified_kinds.push_back(row.kind);
    }
    if (purified_kinds != options.layout_rows) {
        add_warning(result, "layout_conflict", "layout_rows != purify systems rows; purify wins",
                    score.band);
        reported = true;
    }
}

} // namespace

namespace detail {

// 系统级收集（T2）：一个 PurifiedSystem 的问题定位到其所属虚拟页；不读 PurifiedPage 像素。
ConsumedSystem consume_purified_system(const purify::PurifiedSystem& item,
                                       const SystemRuntime& runtime, const SkeletonOptions& options,
                                       bool& polish_warned, int& layout_conflict_page,
                                       SkeletonResult& result) {
    bool reported = layout_conflict_page == runtime.page_index;
    warn_layout_conflict(item.system, options, reported, result);
    if (reported) {
        layout_conflict_page = runtime.page_index;
    }
    return consume_score_system(item.system, runtime.page_index, runtime, options, polish_warned,
                                result);
}

// V 行排序与印刷号误读过滤（纯数值，不依赖页面/像素）。
// T4：原同文件的“行模式合并行兜底检测”（detect_spurious_tolerant_row）随 recover 一起删除。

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

} // namespace detail

struct SkeletonSession::Impl {
    explicit Impl(const SkeletonOptions& options_in) : options(options_in) {
        if (options.string_count_hint > 0) {
            result.meta.string_count = options.string_count_hint;
        }
        sort_systems = options.system_sort_printed;
    }

    // 系统级入口（T2 主路径）：按系统条处理；虚拟页号直接取 system.system.page。
    // 每次 append 必须给出每个虚拟页的完整系统组（按页升序、页内连续，窗口不拆页）：页级
    // 灰度由同页系统条重建并做页级 flatten_and_adaptive_cut，保证与旧页路径逐字节一致；
    // 不完整/乱序页显式返回 E_SKELETON_FAILED（不静默退回条带级 cut）。返回后不保留任何
    // frame.image/mask 引用；system_sort_printed（整批排序）必须在同一次 append 传入全部条带。
    common::Result<void> append_window(std::span<const purify::PurifiedSystem> systems) {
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
        if (systems_seen == 0) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: no purified systems provided");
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
    bool sort_systems{false};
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
    int last_page_seen_{-1}; // 系统路径：已处理的最后一个虚拟页（跨 append 校验升序）
    bool sort_started{false};
};

SkeletonSession::SkeletonSession(const SkeletonOptions& options)
    : impl_(std::make_unique<Impl>(options)) {}

SkeletonSession::~SkeletonSession() = default;
SkeletonSession::SkeletonSession(SkeletonSession&&) noexcept = default;
SkeletonSession& SkeletonSession::operator=(SkeletonSession&&) noexcept = default;

common::Result<void>
SkeletonSession::append_window(std::span<const purify::PurifiedSystem> systems) {
    if (!impl_) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: moved-from session");
    }
    return impl_->append_window(systems);
}

common::Result<MeasureCropWindow> SkeletonSession::take_window() {
    if (!impl_) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: moved-from session");
    }
    return impl_->take_window();
}

common::Result<void> SkeletonSession::finish() {
    if (!impl_) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: moved-from session");
    }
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
    // T4：skeleton 只消费 set.systems；pages 只提供虚拟页元数据与空页口径。
    if (set.systems.empty()) {
        if (set.pages.empty()) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: purified set has no pages");
        }
        bool any_systems = false;
        for (const purify::PurifiedPage& page : set.pages) {
            any_systems = any_systems || !page.systems.empty();
        }
        if (any_systems) {
            return common::make_error(common::ErrorCode::kSkeletonFailed,
                                      "skeleton: no purified systems provided");
        }
        // 整集无系统：保留旧页路径的 no-system 错误与逐页 skeleton_systems_missing 根因。
        std::string detail = "skeleton: no system found on any page";
        for (std::size_t index = 0; index < set.pages.size(); ++index) {
            detail += "; skeleton_systems_missing: page " + std::to_string(index) +
                      " has no purify systems; page skipped";
        }
        return common::make_error(common::ErrorCode::kSkeletonFailed, std::move(detail));
    }
    auto built = build_skeleton(std::span<const purify::PurifiedSystem>(set.systems), options);
    if (!built) {
        return built.error();
    }
    // 部分页无系统：旧页路径逐页告警并跳过；系统路径看不到空页，由 wrapper 补 warning。
    for (std::size_t index = 0; index < set.pages.size(); ++index) {
        if (set.pages[index].systems.empty()) {
            built.value().warnings.push_back(
                {"skeleton_systems_missing",
                 "page " + std::to_string(index) + " has no purify systems; page skipped",
                 std::nullopt});
        }
    }
    return built;
}

} // namespace aiaomr::skeleton
