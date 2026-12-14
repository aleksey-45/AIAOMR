#include "lines/internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 系统行检测入口：line_runs → staff/TAB 或 layout 行匹配 → SystemCore（页面坐标 + 行结构）。
// 线组判据在 lines/ 子模块；本文件只做编排与 SystemCore 组装。

namespace aiaomr::skeleton::detail {

std::vector<SystemCore> find_systems(const Gray& gray, int page_index,
                                     std::vector<SkeletonWarning>& warnings,
                                     const SkeletonThresholds& thresholds,
                                     const std::vector<RowKind>& layout_rows,
                                     double precomputed_cut) {
    std::vector<SystemCore> systems;
    if (gray.empty()) {
        return systems;
    }
    const int staff_lines = std::max(1, kStaffLineCount);
    const double cut = precomputed_cut > 0.0 ? precomputed_cut : adaptive_cut(gray);
    const std::vector<LineRun> runs = line_runs(gray, cut);
    // 显式 staff-only 布局（无 TAB 的五线谱页）不要求额外的横线组。
    const bool staff_only_layout =
        !layout_rows.empty() && std::all_of(layout_rows.begin(), layout_rows.end(),
                                            [](RowKind kind) { return kind == RowKind::kStaff; });
    const std::size_t min_runs =
        static_cast<std::size_t>(staff_lines) + (staff_only_layout ? 0u : 1u);
    if (runs.size() < min_runs) {
        warnings.push_back({"no_system",
                            "not enough horizontal lines: " + std::to_string(runs.size()),
                            std::nullopt});
        return systems;
    }
    const std::vector<int> extents = ink_extents(gray, cut);
    const int min_width = std::max(20, static_cast<int>(gray.width * 0.10));
    const bool guided =
        !layout_rows.empty() && !(layout_rows.size() == 2 && layout_rows[0] == RowKind::kStaff &&
                                  layout_rows[1] == RowKind::kTab);
    if (guided) {
        // 已知垂直结构（如 staff+staff）：按行序列匹配横线组；number 行无横线，不支持。
        std::size_t index = 0;
        while (index < runs.size()) {
            lines::RowMatch match;
            if (!lines::match_layout_rows(runs, index, layout_rows, thresholds, &match)) {
                ++index;
                continue;
            }
            if (match.rows.empty()) {
                ++index;
                continue;
            }
            SystemCore system;
            system.page = page_index;
            system.deg = static_cast<float>(match.spacing);
            for (const SystemRow& row : match.rows) {
                if (row.kind == RowKind::kStaff && system.staff_lines.empty()) {
                    system.staff_lines = row.lines;
                }
                if (row.kind == RowKind::kTab && system.tab_lines.empty()) {
                    system.tab_lines = row.lines;
                }
            }
            const int margin = std::max(8, static_cast<int>(std::lround(match.spacing * 1.5)));
            system.top = std::max(0, static_cast<int>(match.rows.front().lines.front()) - margin);
            system.bottom =
                std::min(gray.height, static_cast<int>(match.rows.back().lines.back()) + margin);
            system.rows = std::move(match.rows);
            systems.push_back(std::move(system));
            index = match.end;
        }
        if (systems.empty()) {
            warnings.push_back({"no_system", "layout rows not found on page", std::nullopt});
        }
        return systems;
    }
    std::size_t index = 0;
    while (index + static_cast<std::size_t>(staff_lines) < runs.size()) {
        const auto staff = lines::find_staff(runs, index, thresholds);
        if (!staff) {
            ++index;
            continue;
        }
        bool partial_tab = false;
        std::optional<lines::TabGroup> tab = lines::find_tab_after(
            gray, cut, runs, index, *staff, partial_tab, warnings, thresholds);
        if (!tab) {
            ++index;
            continue;
        }
        const int width = std::min(extents[static_cast<std::size_t>(runs[index].row())],
                                   extents[static_cast<std::size_t>(tab->top())]);
        if (width < min_width) {
            ++index;
            continue;
        }
        SystemCore system;
        system.page = page_index;
        for (int i = 0; i < staff_lines; ++i) {
            system.staff_lines.push_back(static_cast<float>(runs[index + i].row()));
        }
        for (const int row : tab->rows) {
            system.tab_lines.push_back(static_cast<float>(row));
        }
        system.deg = static_cast<float>(staff->spacing);
        const int margin = std::max(8, static_cast<int>(std::lround(staff->spacing * 1.5)));
        system.top = std::max(0, static_cast<int>(system.staff_lines.front()) - margin);
        system.bottom = std::min(gray.height, tab->bottom() + margin);
        SystemRow staff_row;
        staff_row.kind = RowKind::kStaff;
        staff_row.lines = system.staff_lines;
        SystemRow tab_row;
        tab_row.kind = RowKind::kTab;
        tab_row.lines = system.tab_lines;
        system.rows.push_back(std::move(staff_row));
        system.rows.push_back(std::move(tab_row));
        if (partial_tab) {
            warnings.push_back(
                {"tab_band_partial",
                 "TAB band cut after " + std::to_string(tab->count()) +
                     " strings at y=" + std::to_string(tab->top()) +
                     " (stitch seam?); system kept, measure split falls back to staff band",
                 std::nullopt});
        }
        systems.push_back(std::move(system));
        index = tab->end_index;
    }
    if (systems.empty()) {
        warnings.push_back({"no_system",
                            "no staff+TAB pair found, runs=" + std::to_string(runs.size()) +
                                ", cut=" + std::to_string(cut),
                            std::nullopt});
    }
    return systems;
}

} // namespace aiaomr::skeleton::detail
