#include "aiaomr/skeleton/api.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "api_internal.hpp"
#include "internal.hpp"

// skeleton 编排：按页/系统检测结构，逐格出裁片（measure_cells.cpp），最后收口 meta。
// 序列化在 api_json.cpp；结构记号落表与拍号传播在 api_meta.cpp。
// 系统顺序（M7）：有序页输入默认按输入页序逐页处理（每页内保持检测顺序），不再按类
// （video_scale）全局重排；只有显式 options.system_sort_printed=true（旧滚动视频 legacy）
// 才跨页收集并按行首印刷号排序。

namespace aiaomr::skeleton {

void add_warning(SkeletonResult& result, std::string code, std::string message,
                 std::optional<common::Rect> where) {
    result.warnings.push_back({std::move(code), std::move(message), where});
}

namespace detail {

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
            plan.sort_key = prev_value + (next_value - prev_value) * (index - prev) /
                                            (next - prev);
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

double median_double(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    if (values.size() % 2 == 1) {
        return values[middle];
    }
    return 0.5 * (values[middle - 1] + values[middle]);
}

int median_int(std::vector<int> values) {
    if (values.empty()) {
        return 0;
    }
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

struct UniformGroup {
    std::vector<std::size_t> indices;   // runs 下标（升序）
    double spacing{0.0};
    double deviation{0.0};              // 最大相对间距偏差
};

// 在 [start,end) 的至多 count+2 条连续 run 里枚举 count 条等距线（允许 1–2 条杂线插队），
// 返回间距最均匀的一组。视频页缝残留的 UI 横条会插进等距线组，连续窗口算法会整组失败。
std::optional<UniformGroup> best_uniform_group(const std::vector<LineRun>& runs,
                                               std::size_t start, std::size_t end, int count,
                                               double min_spacing, double tolerance) {
    if (count < 2 || start >= end ||
        static_cast<std::size_t>(count) > end - start) {
        return std::nullopt;
    }
    const std::size_t window =
        std::min(end - start, static_cast<std::size_t>(count) + 2);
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

}  // namespace

std::optional<SystemCore> detect_spurious_tolerant_row(const Gray& gray,
                                                       const std::vector<LineRun>& runs,
                                                       int page_index, int gap_top,
                                                       int gap_bottom, double cut,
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
    const int staff_lines = std::max(2, thresholds.lines.staff_lines);
    const double tolerance = thresholds.lines.line_spacing_tol;
    // staff：5 连（窗口最多 7 条）。间距下限 4px 只是防串行；实际由线位运行长度与
    // TAB 组配对的几何闸保证。
    constexpr double kMinStaffSpacingPx = 4.0;
    for (std::size_t staff_start = begin; staff_start + static_cast<std::size_t>(staff_lines) <=
                                                    end;
         ++staff_start) {
        const std::optional<UniformGroup> staff =
            best_uniform_group(runs, staff_start, end, staff_lines, kMinStaffSpacingPx,
                               std::max(tolerance, 0.55));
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
                const std::vector<int> extents = ink_extents(gray, cut);
                const int min_width = std::max(20, static_cast<int>(gray.width * 0.10));
                const int staff_row = runs[staff->indices.front()].row();
                const int tab_row = runs[tab->indices.front()].row();
                if (staff_row < 0 || staff_row >= static_cast<int>(extents.size()) ||
                    tab_row < 0 || tab_row >= static_cast<int>(extents.size()) ||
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
                const int margin =
                    std::max(8, static_cast<int>(std::lround(staff->spacing * 1.5)));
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
        warnings.push_back({"printed_key_outlier",
                            "dropped printed sort key(s) " + outliers + " > median " +
                                std::to_string(static_cast<int>(median)) + " x " +
                                std::to_string(printed.sort_key_median_ratio) +
                                " (misread; row falls back to interpolation)"});
    }
    // 2) 相邻行同号：保留并按 original_index stable，只记 warning 供解释（不静默）。
    std::vector<std::pair<int, int>> duplicates;   // (value, count)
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
        warnings.push_back({"printed_key_duplicate",
                            "printed " + std::to_string(value) + " read on " +
                                std::to_string(count) + " row(s); keys kept stable"});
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
                warnings.push_back(
                    {"printed_key_chain_jump",
                     "printed key " + std::to_string(sequence[i]) + " after " +
                         std::to_string(sequence[i - 1]) + " jumps " + std::to_string(gap) +
                         " > " + std::to_string(static_cast<int>(limit)) +
                         " (median jump " + std::to_string(median_gap) +
                         "); key kept, row interpolated only if unreadable"});
                ++reported;
            }
        }
    }
}

}  // namespace detail

namespace {

using detail::HeaderRef;

// 精修半径：契约/计划要求“band 内 ±2 px 精修”，是几何口径而非可调阈值。
constexpr int kLinePolishRadiusPx = 2;
// 由近到远的搜索顺序：同墨量时优先保留离 purify 线位最近的行（确定性）。
constexpr std::array<int, 5> kLinePolishOffsets{0, -1, 1, -2, 2};

// 一条系统在本页的来源：旧检测或 purify systems[]（P3）。
struct ConsumedSystem {
    detail::SystemCore core;
    common::Rect band;
    bool from_purify{false};
    bool deg_estimated{false};
    std::vector<purify::MergePart> merged_from;
    double merge_confidence{1.0};
};

// 一页的运行期上下文（灰度/阈值/内容框）；V 排序时需要跨页保留所有页的灰度。
struct PageRuntime {
    const purify::PurifiedPage* page{nullptr};
    int page_index{0};
    detail::Gray gray;
    common::Rect content;
    double cut{0.0};
};

// 一个待处理的 system 行。V：先收集全部页的行、按印刷号排序后再处理；
// P/S：逐页收集后立即按原顺序处理（等价旧路径）。
struct SystemPlan {
    int page_index{0};
    std::size_t page_pos{0};      // 原页内顺序位置（0 起）
    ConsumedSystem consumed;
    std::vector<common::Rect> boxes;
    detail::PrintedChain printed;
    bool boxes_ready{false};
    bool printed_ready{false};
    int first_printed{0};         // 行首第一个 >0 印刷号（排序 key）；0=缺号
    int original_index{0};        // 跨页收集顺序（0 起）
};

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
        warnings.push_back({"line_polish_failed",
                            "system line polish found no ink row; purify lines kept", band});
        warned = true;
    }
}

// purify::ScoreSystem → skeleton 内部 SystemCore：band/deg/rows 直接用 purify 的结果，
// downstream（小节切分/header/号/计数）仍走 skeleton 现有逻辑，坐标是当前净化页。
ConsumedSystem consume_purify_system(const purify::ScoreSystem& score, int page_index,
                                     const common::Rect& content, const detail::Gray& gray,
                                     double cut, const SkeletonOptions& options,
                                     std::vector<SkeletonWarning>& warnings, bool& polish_warned) {
    ConsumedSystem consumed;
    consumed.from_purify = true;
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
        if (row.kind == RowKind::kStaff && core.staff_lines.empty()) {
            core.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && core.tab_lines.empty()) {
            core.tab_lines = row.lines;
        }
        core.rows.push_back(std::move(system_row));
    }
    if (options.polish_system_lines) {
        polish_purify_rows(core, score.band, content, gray, cut, warnings, polish_warned);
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

// 一页的 system 收集：purify systems 优先；混合页/关开关时回退旧整页检测。
std::vector<ConsumedSystem> collect_page_systems(const purify::PurifiedPage& page, int page_index,
                                                 const common::Rect& content,
                                                 const detail::Gray& gray, double cut,
                                                 const SkeletonOptions& options,
                                                 bool any_purify_systems, bool& polish_warned,
                                                 SkeletonResult& result) {
    std::vector<ConsumedSystem> systems;
    if (options.systems_from_purify && !page.systems.empty()) {
        systems.reserve(page.systems.size());
        bool layout_conflict_reported = false;
        for (const purify::ScoreSystem& score : page.systems) {
            if (!options.layout_rows.empty() && !layout_conflict_reported) {
                std::vector<RowKind> purified_kinds;
                purified_kinds.reserve(score.rows.size());
                for (const purify::RowLine& row : score.rows) {
                    purified_kinds.push_back(row.kind);
                }
                if (purified_kinds != options.layout_rows) {
                    add_warning(result, "layout_conflict",
                                "layout_rows != purify systems rows; purify wins", score.band);
                    layout_conflict_reported = true;
                }
            }
            systems.push_back(consume_purify_system(score, page_index, content, gray, cut, options,
                                                    result.warnings, polish_warned));
        }
        return systems;
    }
    if (options.systems_from_purify && any_purify_systems) {
        // 混合页：其它页有 purify systems、本页为空 → 该页回退旧检测并记诊断。
        add_warning(result, "skeleton_legacy_system_detect",
                    "page " + std::to_string(page_index + 1) +
                        " has no purify systems; legacy detection used",
                    std::nullopt);
    }
    std::vector<detail::SystemCore> legacy =
        detail::find_systems(gray, page_index, result.warnings, options.thresholds,
                             options.layout_rows);
    systems.reserve(legacy.size());
    for (detail::SystemCore& core : legacy) {
        ConsumedSystem consumed;
        consumed.band = common::Rect{content.x, core.top, content.width,
                                     core.bottom - core.top};
        consumed.core = std::move(core);
        systems.push_back(std::move(consumed));
    }
    return systems;
}

// 前向声明：实现见下方“UI 竖线伪小节”段。
void sanitize_ui_barline_boxes(const common::Image& image, const detail::SystemCore& system,
                               double cut, std::vector<common::Rect>& boxes,
                               std::vector<SkeletonWarning>& warnings,
                               const purify::Mask* page_mask, const common::Rect& content);

// 懒计算 plan 的小节框（P/S 在处理方法里算，保持 warning 顺序与旧路径一致）。
void ensure_plan_boxes(SystemPlan& plan, const PageRuntime& page, const SkeletonOptions& options,
                       SkeletonResult& result) {
    if (plan.boxes_ready) {
        return;
    }
    plan.boxes = detail::find_measure_boxes(page.gray, plan.consumed.core, page.content, page.cut,
                                            result.warnings, options.thresholds);
    // UI 竖线被当小节线切出的窄伪格：并入相邻真小节。M6 起不再按 video_scale 分支：
    // purify 页 UI mask 可用时用 mask 覆盖率/重叠作证据，不可用时回退彩色几何判据；
    // 干净谱面（无 UI mask、无彩色暗像素）自然 no-op。
    sanitize_ui_barline_boxes(page.page->image, plan.consumed.core, page.cut, plan.boxes,
                              result.warnings,
                              page.page != nullptr ? &page.page->mask : nullptr, page.content);
    plan.boxes_ready = true;
}

// 懒计算印刷号链；行首第一个 >0 号作为该行排序 key（V 收集阶段用）。
void ensure_plan_printed(SystemPlan& plan, const PageRuntime& page,
                         const SkeletonOptions& options, SkeletonResult& result) {
    if (plan.printed_ready) {
        return;
    }
    plan.printed = detail::detect_printed_chain(page.gray, plan.consumed.core, plan.boxes,
                                                page.cut, options.video_scale,
                                                options.thresholds);
    plan.printed_ready = true;
    for (const detail::BoxPrinted& box : plan.printed.boxes) {
        if (box.printed > 0) {
            plan.first_printed = box.printed;
            break;
        }
    }
    for (const SkeletonWarning& warning : plan.printed.warnings) {
        result.warnings.push_back(warning);
    }
}

// 视频 UI 竖线（如 bilibili 播放进度线）在 to_gray 里按“暗彩色→墨”规则映射成黑竖线，会被
// measure_split 当小节线，切出 1.8–2.4 deg 的伪小格（da_shi cell181/150/154：一侧是彩色 UI
// 线、另一侧是真小节线、格内除谱线外无墨）。这里把这种伪格并回相邻真小节——三条同时满足才
// 合并（窄格 + 边界是彩色 UI 竖线 + 格内无字形墨），其余只记 warning，不误丢真小节。
constexpr double kUiBarlineMaxWidthDeg = 3.0;    // 伪格宽上限（dssxk 伪格 1.8–2.4 deg）
constexpr double kUiBarlineColoredRatio = 0.5;   // 边界列在 system 纵向范围内的彩色暗像素占比
constexpr double kUiBarlineMaxGlyphRatio = 0.01; // 格内除谱线外的墨占比上限
constexpr int kUiBarlineBoundarySearchPx = 2;    // 边界列左右搜索（UI 线 2–3 px 粗）
constexpr int kUiBarlineLineExcludePx = 3;       // 判“字形墨”时排除谱线/弦线行 ±3 px
constexpr int kUiBarlineChromaMin = 60;          // 饱和彩色（只认 UI 竖线，不认黑线抗锯齿边）
constexpr int kUiBarlineLuminanceMax = 170;      // 同 to_gray 的“暗彩色→墨”阈值
constexpr int kUiBarlineGlyphChromaMax = 40;     // 判“字形墨”的色度上限（视频叠色 chroma 更高）
constexpr int kUiBarlineGlyphLuminanceMax = 110; // 判“字形墨”的亮度上限（叠色残影约 120–180）

double colored_dark_ratio(const common::Image& image, int x, int y0, int y1) {
    if (image.channels < 3 || x < 0 || x >= image.width || y1 <= y0) {
        return 0.0;
    }
    int colored = 0;
    int total = 0;
    for (int y = y0; y < y1; ++y) {
        const uint8_t* pixel = image.pixel(x, y);
        const int max_channel = std::max(pixel[0], std::max(pixel[1], pixel[2]));
        const int min_channel = std::min(pixel[0], std::min(pixel[1], pixel[2]));
        const int luminance = (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000;
        if (max_channel - min_channel >= kUiBarlineChromaMin &&
            luminance < kUiBarlineLuminanceMax) {
            ++colored;
        }
        ++total;
    }
    return static_cast<double>(colored) / total;
}

// 窄格内除谱线/弦线行以外的墨占比：真小节至少有音符/数字/休止，伪格只剩横线。
double narrow_box_extra_ink(const common::Image& image, const common::Rect& box,
                            const std::vector<float>& line_rows, double cut) {
    if (image.channels < 3 || box.empty() || line_rows.empty() || !(cut > 0.0)) {
        return 1.0;
    }
    const int y0 = std::max(box.y, 0);
    const int y1 = std::min(box.y1(), image.height);
    const int x0 = std::max(box.x + kUiBarlineBoundarySearchPx, 0);
    const int x1 = std::min(box.x1() - kUiBarlineBoundarySearchPx, image.width);
    if (x1 <= x0 || y1 <= y0) {
        return 1.0;
    }
    long long extra = 0;
    long long total = 0;
    for (int y = y0; y < y1; ++y) {
        bool line_row = false;
        for (const float line : line_rows) {
            if (std::abs(static_cast<double>(y) - line) <= kUiBarlineLineExcludePx) {
                line_row = true;
                break;
            }
        }
        for (int x = x0; x < x1; ++x) {
            if (line_row) {
                continue;
            }
            ++total;
            const uint8_t* pixel = image.pixel(x, y);
            const int max_channel = std::max(pixel[0], std::max(pixel[1], pixel[2]));
            const int min_channel = std::min(pixel[0], std::min(pixel[1], pixel[2]));
            const int luminance = (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000;
            // 只把“近中性且足够黑”的像素当字形墨：视频叠色/压缩残影是低对比彩色，
            // 在 to_gray 里也会被映射成暗色，不能算成音符/数字。
            if (max_channel - min_channel <= kUiBarlineGlyphChromaMax &&
                luminance < kUiBarlineGlyphLuminanceMax) {
                ++extra;
            }
        }
    }
    if (total <= 0) {
        return 1.0;
    }
    return static_cast<double>(extra) / static_cast<double>(total);
}

bool ui_barline_boundary(const common::Image& image, int x, int y0, int y1) {
    for (int dx = -kUiBarlineBoundarySearchPx; dx <= kUiBarlineBoundarySearchPx; ++dx) {
        if (colored_dark_ratio(image, x + dx, y0, y1) >= kUiBarlineColoredRatio) {
            return true;
        }
    }
    return false;
}

// 窄伪格合并：左边界是 UI 线 → 并进前一小节；右边界是 UI 线 → 并进后一小节。
// M6：判据不再依赖 video_scale——purify 页 UI mask（bits=255=无证据/UI）可用时，
// 用“页面 UI 覆盖率 + 伪格边界列的 UI 重叠比例”作主证据；mask 不可用/覆盖为 0 时回退
// 彩色暗像素几何证据（原 video_scale 路径的同一判据，不按类名猜）。
constexpr double kUiMaskPageCoverageMin = 0.0002;   // 页面 UI mask 覆盖率下限（判定 mask 可用）
constexpr double kUiMaskBoundaryMin = 0.20;         // 边界列附近 UI 像素比例下限
constexpr double kUiMaskBoxCoverageMin = 0.01;      // 伪格内 UI 比例下限（几何证据之一）

double mask_ratio_columns(const purify::Mask& mask, int center_x, int y0, int y1, int radius) {
    if (mask.empty() || y1 <= y0) {
        return 0.0;
    }
    long long marked = 0;
    long long total = 0;
    for (int x = center_x - radius; x <= center_x + radius; ++x) {
        if (x < 0 || x >= mask.width) {
            continue;
        }
        for (int y = std::max(0, y0); y < std::min(y1, mask.height); ++y) {
            ++total;
            if (mask.at(x, y) != 0) {
                ++marked;
            }
        }
    }
    return total > 0 ? static_cast<double>(marked) / static_cast<double>(total) : 0.0;
}

double mask_page_coverage(const purify::Mask& mask, const common::Rect& content) {
    if (mask.empty() || content.empty()) {
        return 0.0;
    }
    long long marked = 0;
    long long total = 0;
    const int x1 = std::min(content.x1(), mask.width);
    const int y1 = std::min(content.y1(), mask.height);
    for (int y = std::max(0, content.y); y < y1; ++y) {
        for (int x = std::max(0, content.x); x < x1; ++x) {
            ++total;
            if (mask.at(x, y) != 0) {
                ++marked;
            }
        }
    }
    return total > 0 ? static_cast<double>(marked) / static_cast<double>(total) : 0.0;
}

void sanitize_ui_barline_boxes(const common::Image& image, const detail::SystemCore& system,
                               double cut, std::vector<common::Rect>& boxes,
                               std::vector<SkeletonWarning>& warnings,
                               const purify::Mask* page_mask, const common::Rect& content) {
    if (boxes.size() < 2 || system.deg <= 0.0f) {
        return;
    }
    const bool mask_usable =
        page_mask != nullptr && !page_mask->empty() &&
        mask_page_coverage(*page_mask, content) >= kUiMaskPageCoverageMin;
    if (image.channels < 3 && !mask_usable) {
        return;
    }
    std::vector<float> line_rows;
    for (const SystemRow& row : system.rows) {
        line_rows.insert(line_rows.end(), row.lines.begin(), row.lines.end());
    }
    if (line_rows.empty()) {
        return;
    }
    const auto [min_line, max_line] = std::minmax_element(line_rows.begin(), line_rows.end());
    const int y0 = std::max(0, static_cast<int>(std::floor(*min_line)) - 2);
    const int y1 = std::min(image.height, static_cast<int>(std::ceil(*max_line)) + 3);
    if (y1 <= y0) {
        return;
    }
    std::vector<common::Rect> kept;
    kept.reserve(boxes.size());
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        common::Rect box = boxes[index];
        if (box.width <= 0 ||
            static_cast<double>(box.width) >= kUiBarlineMaxWidthDeg * system.deg) {
            kept.push_back(box);
            continue;
        }
        bool left_ui = image.channels >= 3 && ui_barline_boundary(image, box.x, y0, y1);
        bool right_ui =
            image.channels >= 3 && ui_barline_boundary(image, box.x1() - 1, y0, y1);
        if (mask_usable) {
            // mask 主证据：伪格边界列附近被 purify 标为“无证据/UI”的比例；并要求伪格内
            // 也有 UI 覆盖，避免把普通窄小节误并。
            const int radius = std::max(1, kUiBarlineBoundarySearchPx);
            const double left_mask = mask_ratio_columns(*page_mask, box.x, y0, y1, radius);
            const double right_mask =
                mask_ratio_columns(*page_mask, box.x1() - 1, y0, y1, radius);
            const double box_mask = mask_ratio_columns(
                *page_mask, (box.x + box.x1()) / 2, y0, y1, std::max(1, box.width / 2));
            const bool mask_boundary =
                (left_mask >= kUiMaskBoundaryMin || right_mask >= kUiMaskBoundaryMin) &&
                box_mask >= kUiMaskBoxCoverageMin;
            left_ui = left_ui || (mask_boundary && left_mask >= right_mask);
            right_ui = right_ui || (mask_boundary && right_mask > left_mask);
        }
        const double glyph_ratio = narrow_box_extra_ink(image, box, line_rows, cut);
        if ((!left_ui && !right_ui) || glyph_ratio > kUiBarlineMaxGlyphRatio) {
            warnings.push_back({"measure_ui_barline_suspect",
                                "narrow measure box [" + std::to_string(box.x) + "," +
                                    std::to_string(box.x1()) + ") width=" +
                                    std::to_string(box.width) + " not merged (ui_boundary=" +
                                    std::to_string(left_ui || right_ui) + ", extra_ink=" +
                                    std::to_string(glyph_ratio) + ")",
                                box});
            kept.push_back(box);
            continue;
        }
        if (left_ui && !kept.empty()) {
            kept.back().width = box.x1() - kept.back().x;
            warnings.push_back({"measure_ui_barline_merged",
                                "video UI vertical line at x=" + std::to_string(box.x) +
                                    " treated as barline; narrow box [" +
                                    std::to_string(box.x) + "," + std::to_string(box.x1()) +
                                    ") merged into previous measure",
                                box});
            continue;
        }
        if (right_ui && index + 1 < boxes.size()) {
            // 并进后一小节：后格左界提前到伪格左界（删掉 UI 线边界）。
            const int next_right = boxes[index + 1].x1();
            boxes[index + 1].x = box.x;
            boxes[index + 1].width = next_right - box.x;
            warnings.push_back({"measure_ui_barline_merged",
                                "video UI vertical line at x=" + std::to_string(box.x1() - 1) +
                                    " treated as barline; narrow box [" +
                                    std::to_string(box.x) + "," + std::to_string(box.x1()) +
                                    ") merged into next measure",
                                box});
            continue;
        }
        warnings.push_back({"measure_ui_barline_suspect",
                            "narrow measure box [" + std::to_string(box.x) + "," +
                                std::to_string(box.x1()) + ") could not merge (no neighbor)",
                            box});
        kept.push_back(box);
    }
    boxes = std::move(kept);
}

// 处理一个 system 行：layout/detection/cells/记号映射/header 回填。顺序与旧单页循环一致；
// neighbor_top/neighbor_bottom 是本行在页面上的上下硬边界（排序后不连续时退回 0/页高）。
void process_system_plan(SystemPlan& plan, const PageRuntime& page, int neighbor_top,
                         int neighbor_bottom, const SkeletonOptions& options,
                         SkeletonResult& result, std::vector<detail::HeaderRef>& headers,
                         std::vector<SignatureGlyph>& mid_measure_glyphs, int& system_index,
                         int& measure_index, int& expected_printed) {
    const int page_index = page.page_index;
    const detail::Gray& gray = page.gray;
    const SkeletonThresholds& thresholds = options.thresholds;
    const detail::SystemCore& system = plan.consumed.core;
    ++system_index;
    SystemLayout layout;
    layout.index = system_index;
    layout.page = page_index;
    layout.band = plan.consumed.band;
    if (!plan.consumed.from_purify) {
        layout.band = common::Rect{page.content.x, system.top, page.content.width,
                                   system.bottom - system.top};
    }
    layout.deg = system.deg;
    layout.rows = system.rows;
    layout.from_purify = plan.consumed.from_purify;
    layout.deg_estimated = plan.consumed.deg_estimated;
    layout.merged_from = plan.consumed.merged_from;
    layout.merge_confidence = plan.consumed.merge_confidence;
    result.meta.systems.push_back(layout);
    const int system_strings = [&system]() {
        for (const SystemRow& row : system.rows) {
            if (row.kind == RowKind::kTab) {
                return static_cast<int>(row.lines.size());
            }
        }
        return static_cast<int>(system.tab_lines.size());
    }();
    if (result.meta.string_count == 0) {
        result.meta.string_count = system_strings;
    } else if (system_strings > 0 && system_strings != result.meta.string_count) {
        // 弦数真相 = 每格裁片的 tab_lines；跨系统不一致时下游会按首系统读错列。
        // 只 warning 不改读数（是否裁切/漏弦交给下游各自的线位校验）。
        add_warning(result, "string_count_mismatch",
                    "system " + std::to_string(system_index) + ": TAB strings=" +
                        std::to_string(system_strings) + " != first system " +
                        std::to_string(result.meta.string_count),
                    layout.band);
    }
    ensure_plan_boxes(plan, page, options, result);
    if (plan.boxes.empty()) {
        return;
    }
    // S3/S4 hooks：检测函数由并行 stream 提供（internal.hpp 已声明）。
    const detail::SystemHeader header =
        detail::detect_system_header(gray, system, page.cut, thresholds, options.video_scale);
    const detail::StructureMarks marks =
        detail::detect_structure_marks(gray, system, plan.boxes, page.cut, thresholds);
    ensure_plan_printed(plan, page, options, result);
    for (const SkeletonWarning& warning : header.warnings) {
        result.warnings.push_back(warning);
    }
    for (const SkeletonWarning& warning : marks.warnings) {
        result.warnings.push_back(warning);
    }
    // 系统内拍号变更（小节线后）+ 系统末 courtesy；只记事件，不改下游。
    std::vector<SkeletonWarning> time_sig_warnings;
    std::vector<TimeSigEvent> time_events = detail::detect_time_signature_events(
        gray, system, plan.boxes, measure_index + 1, page.cut, thresholds, options.video_scale,
        &time_sig_warnings, &header);
    for (TimeSigEvent& event : time_events) {
        event.page = page_index + 1;
        event.system = system_index;
        result.meta.time_sig_events.push_back(event);
    }
    for (const SkeletonWarning& warning : time_sig_warnings) {
        result.warnings.push_back(warning);
    }
    // 单 staff 行整格左移 / 多 staff 行逐行切线；再把 header 逐行结果回填到 layout。
    const detail::HeaderCut header_cut =
        detail::cut_system_header(gray, system, header, plan.boxes, page.content, page.cut, result);
    // header 字形（review 用；measure 号由首格回填）与逐小节左缘签名字形（裁切用）。
    const std::vector<SignatureGlyph> header_glyphs =
        detail::header_signature_glyphs(header);
    const std::vector<std::vector<SignatureGlyph>> box_signatures =
        detail::detect_measure_signature_glyphs(gray, system, plan.boxes, page.cut, thresholds,
                                                options.video_scale);
    detail::apply_row_headers(result.meta.systems.back(), header);
    const detail::CellContext cell{
        gray,
        page.page->image,
        system,
        marks,
        plan.printed,
        plan.boxes,
        header_cut,
        thresholds,
        page.cut,
        page_index,
        system_index,
        neighbor_top,
        neighbor_bottom,
        options.keep_crop_sub_images,
        &box_signatures,
    };
    std::vector<int> box_global;
    box_global.reserve(plan.boxes.size());
    for (std::size_t box_index = 0; box_index < plan.boxes.size(); ++box_index) {
        if (measure_index >= options.max_measures) {
            add_warning(result, "max_measures_exceeded", "measure limit reached",
                        plan.boxes[box_index]);
            break;
        }
        MeasureCrop measure;
        if (!detail::build_measure_cell(cell, box_index, measure_index, expected_printed, result,
                                        measure)) {
            box_global.push_back(0);
            continue;
        }
        box_global.push_back(measure.index);
        for (SignatureGlyph glyph : box_signatures[box_index]) {
            glyph.measure = measure.index;
            glyph.page = page_index + 1;
            glyph.system = system_index;
            mid_measure_glyphs.push_back(glyph);
            result.meta.signature_glyphs.push_back(glyph);
        }
        result.measures.push_back(std::move(measure));
    }
    detail::map_system_marks(result, marks, box_global);
    int first_measure = 0;
    for (const int value : box_global) {
        if (value > 0) {
            first_measure = value;
            break;
        }
    }
    if (first_measure > 0) {
        for (SignatureGlyph glyph : header_glyphs) {
            glyph.measure = first_measure;
            glyph.page = page_index + 1;
            glyph.system = system_index;
            result.meta.signature_glyphs.push_back(glyph);
        }
    }
    headers.push_back(detail::HeaderRef{box_global.empty() ? 0 : box_global.front(), header});
}

// 全局 meta：首系统值 + 变化点；缺印不等于变化（只在 explicit 且不同时记变化）。
void finalize_meta(SkeletonResult& result, const std::vector<detail::HeaderRef>& headers) {
    bool have_clef = false;
    Clef clef = Clef::kUnknown;
    bool have_key = false;
    KeySignature key;
    for (const HeaderRef& ref : headers) {
        const detail::RowHeader& header = ref.header.first_staff_row();
        if (header.clef_explicit && header.clef != Clef::kUnknown) {
            if (!have_clef) {
                clef = header.clef;
                have_clef = true;
                result.meta.clef = clef;
            } else if (header.clef != clef) {
                result.meta.clef_changes.push_back({ref.measure, header.clef});
                clef = header.clef;
            }
        }
        if (header.key_explicit) {
            if (!have_key) {
                key = KeySignature{ref.measure, header.key_fifths, header.key_major};
                have_key = true;
                result.meta.key = key;
            } else if (header.key_fifths != key.fifths || header.key_major != key.major) {
                key = KeySignature{ref.measure, header.key_fifths, header.key_major};
                result.meta.key_changes.push_back(key);
            }
        }
    }
    const bool have_time = !result.meta.time_signatures.empty();
    if (!have_clef) {
        result.warnings.push_back({"clef_unknown", "system header clef not read", std::nullopt});
    }
    if (!have_key) {
        result.warnings.push_back({"key_unknown", "system header key not read", std::nullopt});
    }
    if (!have_time) {
        result.warnings.push_back({"time_unknown", "system header time not read", std::nullopt});
    }
    // 多小节休止：只记录有计数字形的格；first_measure 用印刷号（无则显示格号）。
    for (const MeasureCrop& measure : result.measures) {
        if (measure.multi_rest_count > 1) {
            result.meta.multi_rests.push_back(
                {measure.printed > 0 ? measure.printed : measure.index, measure.multi_rest_count});
        }
    }
}

// 重排 warning 摘要：只列发生位置变化的行（orig->new），太多时截断。
std::string reorder_summary(const std::vector<int>& order) {
    std::string message = "systems reordered by printed number:";
    int shown = 0;
    for (std::size_t position = 0; position < order.size(); ++position) {
        const int original = order[position];
        if (original == static_cast<int>(position)) {
            continue;
        }
        if (shown >= 16) {
            message += " ...";
            break;
        }
        message += " orig" + std::to_string(original + 1) + "->new" +
                   std::to_string(position + 1);
        ++shown;
    }
    return message;
}

// V 行模式页兜底：purify 行模式把跨帧合并行和普通行一样打包进页，但页缝处残留的视频 UI
// 横条会插进等距线组，使 legacy find_systems 的连续 5 连窗口整条失败（合并行丢失）。
// 这里在页内未被任何 system core 覆盖、且高度足够容纳一整行的空档里做容错行检测并把行
// 补回 systems。只在带跨帧合并证据（page.system_origins 非空）的行模式页上跑：P/S 与本来
// 有序的 V（旧拼接路径，无 origins）逐字节不变。
void recover_uncovered_rows(const PageRuntime& page, std::vector<ConsumedSystem>& systems,
                            const SkeletonOptions& options, SkeletonResult& result,
                            bool require_origin = true) {
    if (systems.empty() || (require_origin && page.page->system_origins.empty())) {
        return;
    }
    std::vector<std::pair<int, int>> intervals;
    intervals.reserve(systems.size());
    std::vector<double> heights;
    heights.reserve(systems.size());
    for (const ConsumedSystem& system : systems) {
        intervals.emplace_back(system.core.top, system.core.bottom);
        heights.push_back(static_cast<double>(system.core.bottom - system.core.top));
    }
    std::sort(intervals.begin(), intervals.end());
    std::sort(heights.begin(), heights.end());
    const double median_height = heights[heights.size() / 2];
    // min_gap = 0.7×band 中位高（内容量，随页面缩放）+ 8px 抗锯齿下限（AA floor）。
    const int min_gap = std::max(8, static_cast<int>(std::lround(0.7 * median_height)));
    std::vector<std::pair<int, int>> gaps;
    int cursor = page.content.y;
    for (const auto& [top, bottom] : intervals) {
        if (top > cursor) {
            gaps.emplace_back(cursor, top);
        }
        cursor = std::max(cursor, bottom);
    }
    if (page.content.y1() > cursor) {
        gaps.emplace_back(cursor, page.content.y1());
    }
    std::vector<detail::LineRun> runs;
    bool runs_ready = false;
    bool recovered = false;
    for (const auto& [gap_top, gap_bottom] : gaps) {
        if (gap_bottom - gap_top < min_gap) {
            continue;
        }
        // 只处理“跨帧合并证据落在空档里”的纵向空档：普通行间留白不需要兜底，避免噪声 warning。
        bool origin_backed = false;
        for (const purify::SystemOrigin& origin : page.page->system_origins) {
            const int overlap_top = std::max(gap_top, origin.band.y);
            const int overlap_bottom = std::min(gap_bottom, origin.band.y1());
            // 0.25×gap 是无量纲重叠比例（内容量），不随分辨率变。
            if (overlap_bottom - overlap_top >=
                static_cast<int>(std::lround(0.25 * (gap_bottom - gap_top)))) {
                origin_backed = true;
                break;
            }
        }
        if (require_origin && !origin_backed) {
            continue;
        }
        if (!runs_ready) {
            runs = detail::line_runs(page.gray, page.cut);
            runs_ready = true;
        }
        std::optional<detail::SystemCore> core = detail::detect_spurious_tolerant_row(
            page.gray, runs, page.page_index, gap_top, gap_bottom, page.cut, options.thresholds);
        const common::Rect gap_box{page.content.x, gap_top, page.content.width,
                                   gap_bottom - gap_top};
        if (!core.has_value()) {
            add_warning(result, "system_row_recovery_failed",
                        "row-mode page " + std::to_string(page.page_index + 1) + " band [" +
                            std::to_string(gap_top) + "," + std::to_string(gap_bottom) +
                            ") not covered by any system; tolerant row detection found no "
                            "staff+TAB",
                        gap_box);
            continue;
        }
        ConsumedSystem consumed;
        consumed.band = common::Rect{page.content.x, core->top, page.content.width,
                                     core->bottom - core->top};
        consumed.core = std::move(*core);
        for (const purify::SystemOrigin& origin : page.page->system_origins) {
            const int x0 = std::max(origin.band.x, consumed.band.x);
            const int y0 = std::max(origin.band.y, consumed.band.y);
            const int x1 = std::min(origin.band.x1(), consumed.band.x1());
            const int y1 = std::min(origin.band.y1(), consumed.band.y1());
            const int overlap = std::max(0, x1 - x0) * std::max(0, y1 - y0);
            if (origin.band.area() > 0 &&
                static_cast<double>(overlap) / origin.band.area() > 0.5) {
                consumed.merged_from = origin.merged_from;
                consumed.merge_confidence = origin.merge_confidence;
                break;
            }
        }
        add_warning(result, "system_row_recovered",
                    "row-mode page " + std::to_string(page.page_index + 1) + " band [" +
                        std::to_string(gap_top) + "," + std::to_string(gap_bottom) +
                        ") not covered by detected systems; recovered row [" +
                        std::to_string(consumed.core.top) + "," +
                        std::to_string(consumed.core.bottom) + ") deg=" +
                        std::to_string(static_cast<int>(std::lround(consumed.core.deg))),
                    gap_box);
        systems.push_back(std::move(consumed));
        recovered = true;
    }
    if (recovered) {
        std::stable_sort(systems.begin(), systems.end(),
                         [](const ConsumedSystem& left, const ConsumedSystem& right) {
                             return left.core.top < right.core.top;
                         });
    }
}

}  // namespace

Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options) {
    SkeletonResult result;
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: purified set has no pages");
    }
    int system_index = 0;
    int measure_index = 0;
    int expected_printed = 0;   // 印刷号链：上一格 printed + 该格展开小节数
    // P3：整集是否真的带了 purify systems（混合页诊断与 contract 输出条件都用它）。
    const bool any_purify_systems =
        options.systems_from_purify &&
        std::any_of(set.pages.begin(), set.pages.end(),
                    [](const purify::PurifiedPage& page) { return !page.systems.empty(); });
    // 输入尺度归一化/容忍行恢复只对 V 截图域启用；P/S 扫描页保留原尺度与原行检测。
    const bool v_domain = set.report.cls == purify::PurifyClass::kV;
    if (!options.systems_from_purify) {
        // 调用方显式要求旧路径：整次 build 只记一次，避免每页刷屏（P5 前兜底开关）。
        add_warning(result, "skeleton_legacy_system_detect",
                    "systems_from_purify=false; legacy whole-page detection used", std::nullopt);
    }
    bool polish_warned = false;
    std::vector<detail::HeaderRef> headers;
    // 系统内换调/换谱号/换拍号字形：用于补 meta.clef_changes/key_changes。
    std::vector<SignatureGlyph> mid_measure_glyphs;
    // 系统排序策略显式化（M7）：不再由类（video_scale）驱动。有序页输入默认按页序处理，
    // 仅当显式开启 system_sort_printed（旧滚动视频 legacy）才跨页按印刷号全局排序。
    const bool sort_systems = options.system_sort_printed;
    std::vector<SystemPlan> plans;             // V：跨页全部行；P/S：单页临时
    std::vector<PageRuntime> page_runtime(set.pages.size());   // V：跨页保留灰度
    for (std::size_t page_index = 0; page_index < set.pages.size(); ++page_index) {
        if (page_index >= static_cast<std::size_t>(std::max(1, options.max_pages))) {
            // 不静默截断：超过页上限直接失败，调用方必须显式调大 max_pages。
            return common::make_error(
                common::ErrorCode::kSkeletonFailed,
                "skeleton: input pages " + std::to_string(set.pages.size()) +
                    " exceed max_pages=" + std::to_string(options.max_pages));
        }
        const purify::PurifiedPage& page = set.pages[page_index];
        PageRuntime runtime;
        runtime.page = &page;
        runtime.page_index = static_cast<int>(page_index);
        runtime.gray = detail::to_gray(page.image);
        if (runtime.gray.empty()) {
            // M7：页被跳过时用显式 page_dropped（带 page_index/原因），不再只留给
            // page_invalid 这类泛化 warning；上层可统计丢页数并升级为 degraded。
            add_warning(result, "page_dropped",
                        "page " + std::to_string(page_index) +
                            " dropped: no decodable image");
            continue;
        }
        runtime.content = common::intersect(
            page.content, common::Rect{0, 0, runtime.gray.width, runtime.gray.height});
        if (runtime.content.empty()) {
            add_warning(result, "page_dropped",
                        "page " + std::to_string(page_index) + " dropped: no content box");
            continue;
        }
        runtime.cut = detail::adaptive_cut(runtime.gray);
        std::vector<ConsumedSystem> systems = collect_page_systems(
            page, static_cast<int>(page_index), runtime.content, runtime.gray, runtime.cut,
            options, any_purify_systems, polish_warned, result);
        if (!sort_systems) {
            // P/S 原路径：本页按原顺序直接处理，邻接边界取本页相邻行（与旧行为一致）。
            // ordered V 页没有 system_origins；若 purify 已给出本页 systems，仍对页内大空隙做
            // 不依赖 origins 的容错行检测，避免短页/放大后漏掉完整 system。
            // 只对横向 row 页启用；P 纵向页保持原路径，避免在 P 的系统间留白误检。
            if (v_domain) {
                recover_uncovered_rows(runtime, systems, options, result, false);
            }
            std::vector<SystemPlan> page_plans;
            page_plans.reserve(systems.size());
            for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
                SystemPlan plan;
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
                process_system_plan(page_plans[system_pos], runtime, neighbor_top,
                                    neighbor_bottom, options, result, headers,
                                    mid_measure_glyphs, system_index, measure_index,
                                    expected_printed);
            }
            continue;
        }
        // V：本页灰度留着，稍后跨页排序后再处理；行模式合并行先兜底补回。
        recover_uncovered_rows(runtime, systems, options, result);
        page_runtime[page_index] = std::move(runtime);
        for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
            SystemPlan plan;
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
        for (SystemPlan& plan : plans) {
            const PageRuntime& page = page_runtime[static_cast<std::size_t>(plan.page_index)];
            ensure_plan_boxes(plan, page, options, result);
            ensure_plan_printed(plan, page, options, result);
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
            add_warning(result, "systems_reordered", reorder_summary(order), std::nullopt);
        }
        for (std::size_t position = 0; position < order.size(); ++position) {
            SystemPlan& plan = plans[static_cast<std::size_t>(order[position])];
            PageRuntime& page = page_runtime[static_cast<std::size_t>(plan.page_index)];
            // 邻接行只在本行自己的页内且原顺序相邻时才作为上下硬边界；否则退回 0/页高，
            // 避免用另一页/隔行的 band 切内容。
            int neighbor_top = 0;
            int neighbor_bottom = page.gray.height;
            if (position > 0) {
                const SystemPlan& prev = plans[static_cast<std::size_t>(order[position - 1])];
                if (prev.page_index == plan.page_index && prev.page_pos + 1 == plan.page_pos) {
                    neighbor_top = prev.consumed.core.bottom;
                }
            }
            if (position + 1 < order.size()) {
                const SystemPlan& next = plans[static_cast<std::size_t>(order[position + 1])];
                if (next.page_index == plan.page_index && next.page_pos == plan.page_pos + 1) {
                    neighbor_bottom = next.consumed.core.top;
                }
            }
            process_system_plan(plan, page, neighbor_top, neighbor_bottom, options, result,
                                headers, mid_measure_glyphs, system_index, measure_index,
                                expected_printed);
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
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: no measure crop produced");
    }
    detail::normalize_barlines(result);
    detail::propagate_time_signatures(result, headers);
    finalize_meta(result, headers);
    detail::apply_signature_meta_changes(result, mid_measure_glyphs);
    return result;
}

}  // namespace aiaomr::skeleton
