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

// TAB 线组：保存实际 y（可能是 runs 里的线，也可能是重扫灰度补回来的浅色线）。
struct TabGroup {
    std::vector<int> rows;     // TAB 弦线 y（页面坐标，升序）
    double spacing{0.0};
    std::size_t end_index{0};  // runs 中第一根 > 最后一根 TAB 线的下标（继续扫描用）
    int count() const { return static_cast<int>(rows.size()); }
    int top() const { return rows.front(); }
    int bottom() const { return rows.back(); }
};

// 在任意 y 列表里枚举 count 条等距线：窗口最多 count+2 条，允许 1–2 条杂线插队。
// line_runs 的横梁/杂线过滤会给线组插入乱序线，连续窗口版 uniform_spacing 会整组失败。
std::optional<std::vector<int>> best_uniform_rows(const std::vector<int>& rows,
                                                  std::size_t begin, std::size_t end,
                                                  int count, double min_spacing, double tol) {
    if (count < 2 || begin >= end ||
        static_cast<std::size_t>(count) > end - begin) {
        return std::nullopt;
    }
    const std::size_t window =
        std::min(end - begin, static_cast<std::size_t>(count) + 2);
    std::optional<std::vector<int>> best;
    double best_deviation = 1e9;
    const unsigned limit = 1u << static_cast<unsigned>(window);
    for (unsigned mask = 1; mask < limit; ++mask) {
        int bits = 0;
        for (unsigned value = mask; value != 0; value &= value - 1) {
            ++bits;
        }
        if (bits != count) {
            continue;
        }
        std::vector<int> picked;
        picked.reserve(static_cast<std::size_t>(count));
        for (std::size_t bit = 0; bit < window; ++bit) {
            if ((mask & (1u << bit)) != 0) {
                picked.push_back(rows[begin + bit]);
            }
        }
        std::vector<int> gaps;
        gaps.reserve(picked.size() - 1);
        for (std::size_t i = 1; i < picked.size(); ++i) {
            gaps.push_back(picked[i] - picked[i - 1]);
        }
        std::vector<int> sorted_gaps = gaps;
        std::sort(sorted_gaps.begin(), sorted_gaps.end());
        const int median = sorted_gaps[sorted_gaps.size() / 2];
        if (median <= 0 || static_cast<double>(median) < min_spacing) {
            continue;
        }
        double deviation = 0.0;
        bool uniform = true;
        for (const int gap : gaps) {
            const double relative =
                std::abs(static_cast<double>(gap) - median) / static_cast<double>(median);
            deviation = std::max(deviation, relative);
            if (relative > tol) {
                uniform = false;
                break;
            }
        }
        if (!uniform || deviation >= best_deviation) {
            continue;
        }
        best_deviation = deviation;
        best = std::move(picked);
    }
    return best;
}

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

// TAB 组从 runs 里取：间隔 > min_spacing、首线到 staff.bottom 的 gap 在带内。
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
        for (int i = 0; i < count; ++i) {
            group.rows.push_back(runs[start + static_cast<std::size_t>(i)].row());
        }
        group.spacing = *spacing;
        group.end_index = start + static_cast<std::size_t>(count);
        return group;
    }
    return std::nullopt;
}

// line_runs 为丢横梁/厚黑带，对“行组厚度 > 2”的组只保留 coverage >= 0.85 的行。视频叠色/页缝
// 会让真 TAB 线变成 3–4 px 厚、coverage 0.66–0.81，于是整根被丢（da_shi 行模式页 10 个 cell
// 因 TAB 只剩 2–3 根而 tab_strings_mismatch 弃权）。这里在 staff 下方 TAB 带按更宽的 coverage
// 门槛重扫灰度行，找回补齐完整等距 TAB 组；找不到才退回旧的 2–3 根 partial 兜底。
std::optional<TabGroup> recover_tab_group(const Gray& gray, double cut,
                                          const std::vector<LineRun>& runs,
                                          const StaffGroup& staff,
                                          const SkeletonThresholds& thresholds) {
    if (gray.empty() || staff.spacing <= 0.0) {
        return std::nullopt;
    }
    // 线行判据比 line_runs 宽：coverage 0.55（正常 0.97，视频叠色后 0.66–0.81），
    // 只为 TAB 带补线；杂线只会让等距组凑不齐，不会单独变成一组 4 连。
    constexpr double kRecoveryMinCoverage = 0.55;
    const int min_gap =
        static_cast<int>(std::ceil(thresholds.lines.tab_gap_min_deg * staff.spacing));
    const int max_gap =
        static_cast<int>(std::floor(thresholds.lines.tab_gap_max_deg * staff.spacing));
    const int zone_top = staff.bottom + 1;
    const int zone_bottom = std::min(gray.height, staff.bottom + max_gap + 1);
    if (zone_bottom <= zone_top) {
        return std::nullopt;
    }
    const int min_extent = std::max(20, static_cast<int>(gray.width * 0.10));
    std::vector<std::pair<int, int>> row_groups;   // [first,last] 页坐标
    for (int y = zone_top; y < zone_bottom; ++y) {
        int count = 0;
        int first = gray.width;
        int last = -1;
        for (int x = 0; x < gray.width; ++x) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++count;
                first = std::min(first, x);
                last = x;
            }
        }
        if (count == 0) {
            continue;
        }
        const int extent = last - first + 1;
        if (extent < min_extent) {
            continue;
        }
        if (static_cast<double>(count) / extent < kRecoveryMinCoverage) {
            continue;
        }
        if (!row_groups.empty() && y - row_groups.back().second <= 2) {
            row_groups.back().second = y;
        } else {
            row_groups.emplace_back(y, y);
        }
    }
    std::vector<int> centers;
    centers.reserve(row_groups.size());
    for (const auto& [first, last] : row_groups) {
        centers.push_back((first + last) / 2);
    }
    if (centers.size() < 4) {
        return std::nullopt;
    }
    for (const int count : {4, 5, 6}) {
        if (centers.size() < static_cast<std::size_t>(count)) {
            continue;
        }
        for (std::size_t begin = 0; begin < centers.size(); ++begin) {
            const int first_gap = centers[begin] - staff.bottom;
            if (first_gap < min_gap) {
                continue;
            }
            if (first_gap > max_gap) {
                break;
            }
            const std::optional<std::vector<int>> rows = best_uniform_rows(
                centers, begin, centers.size(), count,
                thresholds.lines.tab_spacing_ratio * staff.spacing,
                thresholds.lines.line_spacing_tol);
            if (!rows.has_value()) {
                continue;
            }
            std::vector<int> gaps;
            for (std::size_t i = 1; i < rows->size(); ++i) {
                gaps.push_back((*rows)[i] - (*rows)[i - 1]);
            }
            std::sort(gaps.begin(), gaps.end());
            TabGroup group;
            group.rows = *rows;
            group.spacing = static_cast<double>(gaps[gaps.size() / 2]);
            for (std::size_t index = 0; index < runs.size(); ++index) {
                if (runs[index].row() > group.bottom()) {
                    group.end_index = index;
                    break;
                }
            }
            if (group.end_index == 0) {
                group.end_index = runs.size();
            }
            return group;
        }
    }
    return std::nullopt;
}

// 在五线下沿之后找 TAB 组：先在 runs 里找完整（4–6 弦）；失败则重扫灰度找被厚组门槛丢掉的
// 浅色线补成完整组；仍失败才退回不完整（2–3 弦）——后者会让 measure 层 tab_strings_mismatch
// 弃权，所以能补全时不让它发生。
std::optional<TabGroup> find_tab_after(const Gray& gray, double cut,
                                       const std::vector<LineRun>& runs,
                                       std::size_t staff_start, const StaffGroup& staff,
                                       bool& partial, std::vector<SkeletonWarning>& warnings,
                                       const SkeletonThresholds& thresholds) {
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
    if (auto tab = recover_tab_group(gray, cut, runs, staff, thresholds)) {
        std::string rows_text;
        for (const int row : tab->rows) {
            if (!rows_text.empty()) {
                rows_text += ",";
            }
            rows_text += std::to_string(row);
        }
        warnings.push_back({"tab_lines_recovered",
                            "TAB line group recovered by rescanning pale rows at y=[" +
                                rows_text + "]; line_runs dropped string(s) as thick band",
                            std::nullopt});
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
            find_tab_after(gray, cut, runs, index, *staff, partial_tab, warnings, thresholds);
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
        warnings.push_back({"no_system", "no staff+TAB pair found, runs=" + std::to_string(runs.size()) + ", cut=" + std::to_string(cut), std::nullopt});
    }
    return systems;
}

}  // namespace aiaomr::skeleton::detail
