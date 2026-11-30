#include "internal.hpp"

#include <cstddef>
#include <utility>
#include <vector>

// 已知垂直结构（如 staff+staff）在横线 run 序列上的匹配：逐 layout 行定位 staff/TAB 组。

namespace aiaomr::skeleton::detail::lines {

// 按 layout 行序列在 runs 里匹配一组行；number 行无横线不支持。
bool match_layout_rows(const std::vector<LineRun>& runs, std::size_t start,
                       const std::vector<RowKind>& layout, const SkeletonThresholds& thresholds,
                       RowMatch* match) {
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
                row.lines.push_back(
                    static_cast<float>(runs[cursor + static_cast<std::size_t>(i)].row()));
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
                    row.lines.push_back(
                        static_cast<float>(runs[scan + static_cast<std::size_t>(i)].row()));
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

} // namespace aiaomr::skeleton::detail::lines
