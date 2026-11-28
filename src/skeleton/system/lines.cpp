#include "../internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace aiaomr::skeleton::detail {
namespace {

std::optional<double> uniform_spacing(const std::vector<LineRun>& runs, std::size_t start,
                                      int count, double tol) {
    if (start + static_cast<std::size_t>(count) > runs.size()) {
        return std::nullopt;
    }
    std::vector<int> centers;
    centers.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        centers.push_back(runs[start + static_cast<std::size_t>(i)].row());
    }
    std::vector<int> gaps;
    for (std::size_t i = 1; i < centers.size(); ++i) {
        gaps.push_back(centers[i] - centers[i - 1]);
    }
    std::sort(gaps.begin(), gaps.end());
    const double median = static_cast<double>(gaps[gaps.size() / 2]);
    if (median <= 0.0) {
        return std::nullopt;
    }
    for (const int gap : gaps) {
        if (std::abs(static_cast<double>(gap) - median) > tol * median) {
            return std::nullopt;
        }
    }
    return median;
}

struct StaffGroup {
    std::size_t start{0};
    int top{0};
    int bottom{0};
    double spacing{0.0};
};

struct TabGroup {
    std::size_t start{0};
    int count{0};
    int top{0};
    int bottom{0};
    double spacing{0.0};
};

std::optional<StaffGroup> find_staff(const std::vector<LineRun>& runs, std::size_t start,
                                     const SkeletonThresholds& thresholds) {
    const auto spacing = uniform_spacing(runs, start, thresholds.lines.staff_lines,
                                         thresholds.lines.line_spacing_tol);
    if (!spacing) {
        return std::nullopt;
    }
    StaffGroup group;
    group.start = start;
    group.top = runs[start].row();
    group.bottom = runs[start + static_cast<std::size_t>(thresholds.lines.staff_lines) - 1].row();
    group.spacing = *spacing;
    return group;
}

std::optional<TabGroup> find_tab(const std::vector<LineRun>& runs, std::size_t start,
                                 double min_spacing, double min_gap, double max_gap,
                                 int above, std::initializer_list<int> counts,
                                 const SkeletonThresholds& thresholds) {
    if (start >= runs.size()) {
        return std::nullopt;
    }
    const double gap = static_cast<double>(runs[start].row() - above);
    if (gap < min_gap || gap > max_gap) {
        return std::nullopt;
    }
    for (const int count : counts) {
        if (start + static_cast<std::size_t>(count) > runs.size()) {
            continue;
        }
        const auto spacing =
            uniform_spacing(runs, start, count, thresholds.lines.line_spacing_tol);
        if (!spacing || *spacing <= min_spacing) {
            continue;
        }
        TabGroup group;
        group.start = start;
        group.count = count;
        group.top = runs[start].row();
        group.bottom = runs[start + static_cast<std::size_t>(count) - 1].row();
        group.spacing = *spacing;
        return group;
    }
    return std::nullopt;
}

// 在五线下沿之后找 TAB 组：先完整（4–6 弦），找不到再退回不完整（2–3 弦）。
// 视频拼接缝可能横切一条系统的 TAB 带，只剩 2–3 根可见弦；不找回就会丢整个系统。
std::optional<TabGroup> find_tab_after(const std::vector<LineRun>& runs,
                                       std::size_t staff_start, const StaffGroup& staff,
                                       bool& partial, const SkeletonThresholds& thresholds) {
    partial = false;
    const auto try_scan = [&](std::initializer_list<int> counts)
        -> std::optional<TabGroup> {
        std::size_t cursor = staff_start + static_cast<std::size_t>(thresholds.lines.staff_lines);
        while (cursor < runs.size()) {
            const double gap = static_cast<double>(runs[cursor].row() - staff.bottom);
            if (gap > thresholds.lines.tab_gap_max_deg * staff.spacing) {
                break;
            }
            std::optional<TabGroup> tab =
                find_tab(runs, cursor, thresholds.lines.tab_spacing_ratio * staff.spacing,
                         thresholds.lines.tab_gap_min_deg * staff.spacing,
                         thresholds.lines.tab_gap_max_deg * staff.spacing, staff.bottom, counts,
                         thresholds);
            if (tab) {
                return tab;
            }
            ++cursor;
        }
        return std::nullopt;
    };
    if (auto tab = try_scan({4, 5, 6})) {
        return tab;
    }
    if (auto tab = try_scan({3, 2})) {
        partial = true;
        return tab;
    }
    return std::nullopt;
}

// 已知垂直结构（如 staff+staff）的匹配结果：rows 为页面坐标的行，end 为最后一行之后的下标。
struct RowMatch {
    std::vector<SystemRow> rows;
    std::size_t end{0};
    double spacing{0.0};
};

// 按 layout 行序列在 runs 里匹配一组行；number 行无横线不支持。
bool match_layout_rows(const std::vector<LineRun>& runs, std::size_t start,
                       const std::vector<RowKind>& layout,
                       const SkeletonThresholds& thresholds, RowMatch* match) {
    *match = RowMatch{};
    std::size_t cursor = start;
    double staff_spacing = 0.0;
    double tab_spacing = 0.0;
    for (const RowKind kind : layout) {
        if (kind == RowKind::kNumber) {
            return false;
        }
        if (kind == RowKind::kStaff) {
            const auto staff = find_staff(runs, cursor, thresholds);
            if (!staff) {
                return false;
            }
            if (staff_spacing <= 0.0) {
                staff_spacing = staff->spacing;
            }
            SystemRow row;
            row.kind = RowKind::kStaff;
            for (int i = 0; i < thresholds.lines.staff_lines; ++i) {
                row.lines.push_back(static_cast<float>(
                    runs[cursor + static_cast<std::size_t>(i)].row()));
            }
            cursor += static_cast<std::size_t>(thresholds.lines.staff_lines);
            match->rows.push_back(std::move(row));
            continue;
        }
        // TAB 行：在上一行下方按弦距 > 1.2×五线间距、间距落在 gap 带内找 2–6 根等距线。
        const double bottom =
            match->rows.empty() ? 0.0 : static_cast<double>(match->rows.back().lines.back());
        const double ref = staff_spacing > 0.0 ? staff_spacing : tab_spacing;
        if (ref <= 0.0) {
            return false;
        }
        const double min_gap = thresholds.lines.tab_gap_min_deg * ref;
        const double max_gap = thresholds.lines.tab_gap_max_deg * ref;
        const double min_spacing = thresholds.lines.tab_spacing_ratio * ref;
        bool found = false;
        for (std::size_t scan = cursor; scan < runs.size() && !found; ++scan) {
            const double gap = static_cast<double>(runs[scan].row()) - bottom;
            if (!match->rows.empty() && gap > max_gap) {
                break;
            }
            for (const int count : {4, 5, 6, 3, 2}) {
                if (scan + static_cast<std::size_t>(count) > runs.size()) {
                    continue;
                }
                const auto spacing =
                    uniform_spacing(runs, scan, count, thresholds.lines.line_spacing_tol);
                if (!spacing || *spacing <= min_spacing) {
                    continue;
                }
                if (!match->rows.empty() && gap < min_gap) {
                    continue;
                }
                SystemRow row;
                row.kind = RowKind::kTab;
                for (int i = 0; i < count; ++i) {
                    row.lines.push_back(static_cast<float>(
                        runs[scan + static_cast<std::size_t>(i)].row()));
                }
                cursor = scan + static_cast<std::size_t>(count);
                if (tab_spacing <= 0.0) {
                    tab_spacing = *spacing;
                }
                match->rows.push_back(std::move(row));
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    match->end = cursor;
    match->spacing = staff_spacing > 0.0 ? staff_spacing : tab_spacing;
    return match->spacing > 0.0;
}

}  // namespace

std::vector<SystemCore> find_systems(const Gray& gray, int page_index,
                                     std::vector<SkeletonWarning>& warnings,
                                     const SkeletonThresholds& thresholds,
                                     const std::vector<RowKind>& layout_rows) {
    std::vector<SystemCore> systems;
    if (gray.empty()) {
        return systems;
    }
    const int staff_lines = std::max(1, thresholds.lines.staff_lines);
    const double cut = adaptive_cut(gray);
    const std::vector<LineRun> runs = line_runs(gray, cut);
    if (runs.size() < static_cast<std::size_t>(staff_lines + 1)) {
        warnings.push_back({"no_system", "not enough horizontal lines: " +
                                             std::to_string(runs.size()),
                            std::nullopt});
        return systems;
    }
    const std::vector<int> extents = ink_extents(gray, cut);
    const int min_width = std::max(20, static_cast<int>(gray.width * 0.10));
    const bool guided =
        !layout_rows.empty() &&
        !(layout_rows.size() == 2 && layout_rows[0] == RowKind::kStaff &&
          layout_rows[1] == RowKind::kTab);
    if (guided) {
        // 已知垂直结构（如 staff+staff）：按行序列匹配横线组；number 行无横线，不支持。
        std::size_t index = 0;
        while (index < runs.size()) {
            RowMatch match;
            if (!match_layout_rows(runs, index, layout_rows, thresholds, &match)) {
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
            system.bottom = std::min(
                gray.height, static_cast<int>(match.rows.back().lines.back()) + margin);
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
        const auto staff = find_staff(runs, index, thresholds);
        if (!staff) {
            ++index;
            continue;
        }
        bool partial_tab = false;
        std::optional<TabGroup> tab =
            find_tab_after(runs, index, *staff, partial_tab, thresholds);
        if (!tab) {
            ++index;
            continue;
        }
        const int width = std::min(extents[static_cast<std::size_t>(runs[index].row())],
                                   extents[static_cast<std::size_t>(runs[tab->start].row())]);
        if (width < min_width) {
            ++index;
            continue;
        }
        SystemCore system;
        system.page = page_index;
        for (int i = 0; i < staff_lines; ++i) {
            system.staff_lines.push_back(static_cast<float>(runs[index + i].row()));
        }
        for (int i = 0; i < tab->count; ++i) {
            system.tab_lines.push_back(
                static_cast<float>(runs[tab->start + static_cast<std::size_t>(i)].row()));
        }
        system.deg = static_cast<float>(staff->spacing);
        const int margin = std::max(8, static_cast<int>(std::lround(staff->spacing * 1.5)));
        system.top = std::max(0, static_cast<int>(system.staff_lines.front()) - margin);
        system.bottom = std::min(gray.height, static_cast<int>(system.tab_lines.back()) + margin);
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
                 "TAB band cut after " + std::to_string(tab->count) +
                     " strings at y=" + std::to_string(tab->top) +
                     " (stitch seam?); system kept, measure split falls back to staff band",
                 std::nullopt});
        }
        systems.push_back(std::move(system));
        index = tab->start + static_cast<std::size_t>(tab->count);
    }
    if (systems.empty()) {
        warnings.push_back({"no_system", "no staff+TAB pair found, runs=" + std::to_string(runs.size()) + ", cut=" + std::to_string(cut), std::nullopt});
    }
    return systems;
}

}  // namespace aiaomr::skeleton::detail
