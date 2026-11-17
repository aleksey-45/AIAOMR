// 符尾钩（R-17）：只在没有横梁入射的符干自由端窗口里数钩。结构计数用行内多段 /
// 纵向笔画层（被擦谱线行做桥接）；认不准给 -1（上层 abstain），不猜。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure::detail {

namespace rt = rhythm;

namespace {

// 逐行数横向笔画段：返回 (一行的最大段数, 出现 >=2 段的行的支持数)。
std::pair<int, int> flag_row_runs(const rt::Component& flag, int min_run) {
    int best = 0;
    int support = 0;
    for (int y = 0; y < flag.height(); ++y) {
        int runs = 0;
        int length = 0;
        for (int x = 0; x < flag.width(); ++x) {
            if (flag.at(flag.x0 + x, flag.y0 + y) != 0) {
                ++length;
            } else {
                if (length >= min_run) {
                    ++runs;
                }
                length = 0;
            }
        }
        if (length >= min_run) {
            ++runs;
        }
        if (runs >= 2) {
            ++support;
        }
        best = std::max(best, runs);
    }
    return {best, support};
}

// 逐列数纵向笔画层数：取"至少 min_support 列支持"的最大层数（被擦谱线行做桥接）。
int flag_column_layers(const rt::Component& flag, const StaffContext& staff, int min_rows,
                       int min_support) {
    std::vector<int> counts;
    for (int x = 0; x < flag.width(); ++x) {
        std::vector<int> rows;
        for (int y = 0; y < flag.height(); ++y) {
            if (flag.at(flag.x0 + x, flag.y0 + y) != 0) {
                rows.push_back(flag.y0 + y);
            }
        }
        if (rows.empty()) {
            continue;
        }
        std::vector<std::pair<int, int>> strokes;
        int start = rows.front();
        int previous = rows.front();
        for (std::size_t index = 1; index < rows.size(); ++index) {
            bool bridged = true;
            for (int y = previous + 1; y < rows[index]; ++y) {
                if (!row_is_staff_line(y, staff)) {
                    bridged = false;
                    break;
                }
            }
            if (rows[index] - previous == 1 || bridged) {
                previous = rows[index];
            } else {
                strokes.emplace_back(start, previous);
                start = rows[index];
                previous = rows[index];
            }
        }
        strokes.emplace_back(start, previous);
        int layers = 0;
        for (const auto& stroke : strokes) {
            if (stroke.second - stroke.first + 1 >= min_rows) {
                ++layers;
            }
        }
        counts.push_back(layers);
    }
    if (counts.empty()) {
        return 0;
    }
    int best = 0;
    for (int value = 1; value <= rt::kFlagMaxHooks; ++value) {
        const int support = static_cast<int>(std::count(counts.begin(), counts.end(), value));
        if (support >= min_support) {
            best = std::max(best, value);
        }
    }
    return best;
}

}  // namespace

void detect_flags(const rt::BinaryImage& no_lines, const StaffContext& staff,
                  std::vector<StemCandidate>& stems) {
    const int merge_gap = px_of(rt::kFlagRowMergeDeg, staff.deg);
    const double min_area = rt::kFlagMinAreaDeg2 * staff.deg * staff.deg;
    const double min_height = rt::kFlagMinHeightDeg * staff.deg;
    const double min_width = rt::kFlagMinWidthDeg * staff.deg;
    const int min_run = std::max(1, round_to_int(rt::kFlagMinWidthDeg * staff.deg));
    const int min_rows = std::max(1, round_to_int(rt::kFlagHookMinRunDeg * staff.deg));
    const int min_support = std::max(1, round_to_int(rt::kFlagHookMinSupportDeg * staff.deg));
    for (StemCandidate& stem : stems) {
        if (stem.beamed || !stem.direction_known) {
            stem.flag_hooks = 0;
            continue;
        }
        const double free_y = stem.direction_up ? static_cast<double>(stem.top)
                                                : static_cast<double>(stem.bottom);
        const double stem_length = static_cast<double>(stem.bottom - stem.top + 1);
        const double outside = rt::kFlagDyDeg * staff.deg;
        const double flag_side = rt::kFlagSideRatio * stem_length;
        const double x_left = stem.x - rt::kFlagStemMarginDeg * staff.deg;
        const double x_right = stem.x + rt::kFlagWindowDeg * staff.deg;
        const double y_top = stem.direction_up ? free_y - outside : free_y - flag_side;
        const double y_bottom = stem.direction_up ? free_y + flag_side : free_y + outside;
        const int x0 = std::max(0, static_cast<int>(std::floor(x_left)));
        const int x1 = std::min(staff.width, static_cast<int>(std::ceil(x_right)) + 1);
        const int y0 = std::max(0, static_cast<int>(std::floor(y_top)));
        const int y1 = std::min(staff.height, static_cast<int>(std::ceil(y_bottom)) + 1);
        if (x1 - x0 < 2 || y1 - y0 < 2) {
            stem.flag_hooks = 0;
            continue;
        }
        std::vector<rt::Component> components =
            rt::connected_components_rect(no_lines, x0, y0, x1, y1);
        std::vector<rt::Component> filtered;
        for (rt::Component& component : components) {
            if (component.area < 4) {
                continue;
            }
            filtered.push_back(std::move(component));
        }
        std::vector<rt::Component> merged =
            merge_fragments(std::move(filtered), 0.45, merge_gap);
        if (merged.empty()) {
            stem.flag_hooks = 0;
            continue;
        }
        // 先按"离自由端最近"挑，全部离得远时再取最大墨团。
        int chosen = -1;
        double chosen_distance = std::numeric_limits<double>::infinity();
        for (int index = 0; index < static_cast<int>(merged.size()); ++index) {
            const rt::Component& component = merged[static_cast<std::size_t>(index)];
            const double distance =
                std::min(std::abs(static_cast<double>(component.y0) - free_y),
                         std::abs(static_cast<double>(component.y1) - free_y));
            if (distance <= rt::kFlagRowMergeDeg * staff.deg &&
                (chosen < 0 || distance < chosen_distance ||
                 (distance == chosen_distance &&
                  component.area > merged[static_cast<std::size_t>(chosen)].area))) {
                chosen = index;
                chosen_distance = distance;
            }
        }
        if (chosen < 0) {
            double best_area = 0.0;
            for (int index = 0; index < static_cast<int>(merged.size()); ++index) {
                const rt::Component& component = merged[static_cast<std::size_t>(index)];
                if (static_cast<double>(component.area) > best_area) {
                    best_area = static_cast<double>(component.area);
                    chosen = index;
                }
            }
        }
        if (chosen < 0) {
            stem.flag_hooks = 0;
            continue;
        }
        const rt::Component& flag = merged[static_cast<std::size_t>(chosen)];
        const double width = static_cast<double>(flag.width());
        const double height = static_cast<double>(flag.height());
        if (static_cast<double>(flag.area) < min_area || height < min_height ||
            width < min_width) {
            stem.flag_hooks = 0;
            continue;
        }
        if (height < width * rt::kFlagFlattenRatio) {
            // 宽 > 高 = 被窗口裁断的斜横梁残片，不是符尾。
            stem.flag_hooks = 0;
            continue;
        }
        stem.flag_box = Rect{flag.x0, flag.y0, flag.width(), flag.height()};
        // 结构计数：行内多段（多钩并排）或纵向多笔画层（钩叠在符干方向上）。
        const std::pair<int, int> runs = flag_row_runs(flag, min_run);
        const int layers = flag_column_layers(flag, staff, min_rows, min_support);
        // 单钩：行内只有 1 段、纵向也只有 1 层。多钩在两条证据里至少一条能分开
        // （横向并排的钩在某行出现多段，叠起来的钩在同一列出现多层）。
        int hooks = 0;
        if (runs.first <= 1 && layers <= 1) {
            hooks = 1;
        } else {
            const int candidates = std::max(runs.first, std::min(layers, rt::kFlagMaxHooks));
            if (candidates >= 1 && candidates <= rt::kFlagMaxHooks) {
                hooks = candidates;
            }
        }
        if (hooks < 1 || hooks > rt::kFlagMaxHooks) {
            stem.flag_hooks = -1;   // 认不准：交给上层 abstain，不猜
            continue;
        }
        stem.flag_hooks = hooks;
        stem.flag_confidence = 0.80;
    }
}

}  // namespace aiaomr::measure::detail
