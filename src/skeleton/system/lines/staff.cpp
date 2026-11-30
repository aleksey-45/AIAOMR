#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

// 五线组定位：横线 run 等距判据（uniform_spacing，TAB/layout 复用同一套容差）与组截取。

namespace aiaomr::skeleton::detail::lines {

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

} // namespace aiaomr::skeleton::detail::lines
