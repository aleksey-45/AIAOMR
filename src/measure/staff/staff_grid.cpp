#include "staff_grid.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace aiaomr::measure::detail::staff {

NoteGrid build_note_grid(const std::vector<float>& staff_lines, double deg, int image_height) {
    NoteGrid grid;
    if (staff_lines.size() < 2) {
        return grid;
    }
    const float middle = staff_lines.size() >= 3
                             ? staff_lines[2]
                             : (staff_lines.front() + staff_lines.back()) / 2.0f;
    // 视频帧/实扫的五线间距不严格等于 deg（雨爱实测 13.5 vs deg 14）。线/间位置优先用
    // 真实五线坐标，五线外用边缘间距外推，否则谱表下方第一条加线会偏 2-3px，
    // 低音头被判 notehead_off_staff。
    const double unit_above = static_cast<double>(staff_lines[1] - staff_lines[0]);
    const double unit_below =
        static_cast<double>(staff_lines.back() - staff_lines[staff_lines.size() - 2]);
    const auto y_for_step = [&](int step) -> float {
        if (step >= 0) {
            if ((step & 1) == 0) {
                const int line_index = 2 + step / 2;
                if (line_index <= static_cast<int>(staff_lines.size()) - 1) {
                    return staff_lines[static_cast<std::size_t>(line_index)];
                }
                return static_cast<float>(
                    staff_lines.back() +
                    (line_index - (static_cast<int>(staff_lines.size()) - 1)) * unit_below);
            }
            const int lower = 2 + (step - 1) / 2;
            if (lower + 1 <= static_cast<int>(staff_lines.size()) - 1) {
                return 0.5f * (staff_lines[static_cast<std::size_t>(lower)] +
                               staff_lines[static_cast<std::size_t>(lower + 1)]);
            }
            return static_cast<float>(
                staff_lines.back() +
                (lower - (static_cast<int>(staff_lines.size()) - 1)) * unit_below +
                0.5 * unit_below);
        }
        const int k = -step;
        if ((k & 1) == 0) {
            const int line_index = 2 - k / 2;
            if (line_index >= 0) {
                return staff_lines[static_cast<std::size_t>(line_index)];
            }
            return static_cast<float>(staff_lines.front() + line_index * unit_above);
        }
        const int lower = 2 - (k + 1) / 2;
        if (lower >= 0) {
            return 0.5f * (staff_lines[static_cast<std::size_t>(lower)] +
                           staff_lines[static_cast<std::size_t>(lower + 1)]);
        }
        return static_cast<float>(staff_lines.front() + (lower + 0.5) * unit_above);
    };
    const double half = deg / 2.0;
    const int max_steps = static_cast<int>(std::ceil(
                              std::max(static_cast<double>(middle),
                                       image_height - static_cast<double>(middle)) /
                              half)) +
                          2;
    grid.y.reserve(static_cast<std::size_t>(2 * max_steps + 1));
    grid.steps.reserve(static_cast<std::size_t>(2 * max_steps + 1));
    for (int step = -max_steps; step <= max_steps; ++step) {
        const float y = y_for_step(step);
        if (y >= 0.0f && y < static_cast<float>(image_height)) {
            grid.y.push_back(y);
            grid.steps.push_back(step);
        }
    }
    return grid;
}

}  // namespace aiaomr::measure::detail::staff
