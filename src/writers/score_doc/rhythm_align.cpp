#include "rhythm_align.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aiaomr::writers::detail {

double align_tolerance(double deg) { return 0.75 * deg; }

std::vector<int> align_columns(const std::vector<RhythmEvent>& events,
                               const std::vector<double>& column_x, double tolerance) {
    // 只允许音符事件接数字：休止没有符头，不能承接 TAB 数字。
    std::vector<int> event_indices;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (!events[i].rest) {
            event_indices.push_back(static_cast<int>(i));
        }
    }
    const std::size_t n = event_indices.size();
    const std::size_t m = column_x.size();
    std::vector<int> column_event(m, -1);
    if (n == 0 || m == 0) {
        return column_event;
    }
    // score = 命中数 * 1000 - 归一化距离；skip 得 0，同等命中数下优先近距离。
    struct Cell {
        int score{0};
        int prev_i{-1};
        int prev_j{-1};
        bool matched{false};
    };
    std::vector<std::vector<Cell>> dp(n + 1, std::vector<Cell>(m + 1));
    for (std::size_t i = 1; i <= n; ++i) {
        for (std::size_t j = 1; j <= m; ++j) {
            Cell best = dp[i - 1][j];
            const Cell& skip_column = dp[i][j - 1];
            if (skip_column.score > best.score) {
                best = skip_column;
            }
            const double dx =
                std::abs(events[static_cast<std::size_t>(event_indices[i - 1])].x -
                         column_x[j - 1]);
            if (dx <= tolerance) {
                Cell matched = dp[i - 1][j - 1];
                matched.score += 1000 - static_cast<int>(std::lround(1000.0 * dx / tolerance));
                matched.prev_i = static_cast<int>(i - 1);
                matched.prev_j = static_cast<int>(j - 1);
                matched.matched = true;
                if (matched.score > best.score) {
                    best = matched;
                }
            }
            dp[i][j] = best;
        }
    }
    std::size_t i = n;
    std::size_t j = m;
    while (i > 0 && j > 0) {
        const Cell& cell = dp[i][j];
        if (cell.matched && cell.prev_i == static_cast<int>(i - 1) &&
            cell.prev_j == static_cast<int>(j - 1)) {
            column_event[j - 1] = event_indices[i - 1];
            i = static_cast<std::size_t>(cell.prev_i);
            j = static_cast<std::size_t>(cell.prev_j);
            continue;
        }
        if (dp[i - 1][j].score == cell.score) {
            --i;
        } else {
            --j;
        }
    }
    return column_event;
}

} // namespace aiaomr::writers::detail
