// 符干候选（R-15）：逐列最长暗行程 + 相邻列合并 + 去符头/横梁行 + 曲线/厚度/小节线闸门；
// 以及符头 ↔ 符干附着（一根干可收多个头 = 和弦）与符干方向。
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

struct ColumnRun {
    int x{0};
    int top{0};
    int bottom{0};
};

// (previous_row, current_row) 之间的空行是否全部是被擦掉的谱线行（同一符干被线切开的桥接）。
bool all_rows_are_staff(int previous_row, int current_row, const StaffContext& staff) {
    for (int y = previous_row + 1; y < current_row; ++y) {
        if (!row_is_staff_line(y, staff)) {
            return false;
        }
    }
    return true;
}

struct StemGroup {
    int x0{0};
    int x1{0};
    int top{0};
    int bottom{0};
    std::vector<ColumnRun> columns;
};

// 逐列取被擦谱线行桥接后的最长暗行程。
std::vector<ColumnRun> column_candidates(const rt::BinaryImage& no_lines,
                                         const StaffContext& staff) {
    std::vector<ColumnRun> candidates;
    const int gap = px_of(rt::kStemGapDeg, staff.deg);
    const int min_length = std::max(2, round_to_int(rt::kStemLengthMinDeg * staff.deg));
    const int y0 = staff.stem_band.y0;
    const int y1 = staff.stem_band.y1;
    for (int x = 0; x < staff.width; ++x) {
        bool in_run = false;
        int run_start = 0;
        int previous_ink = -1000;
        int best_length = 0;
        int best_start = 0;
        int best_end = 0;
        const auto commit = [&](int end_row) {
            const int length = end_row - run_start + 1;
            if (length > best_length) {
                best_length = length;
                best_start = run_start;
                best_end = end_row;
            }
        };
        for (int y = y0; y < y1; ++y) {
            if (no_lines.at(x, y) == 0) {
                continue;
            }
            if (!in_run) {
                in_run = true;
                run_start = y;
                previous_ink = y;
                continue;
            }
            const bool bridged = y - previous_ink - 1 <= gap ||
                                 all_rows_are_staff(previous_ink, y, staff);
            if (!bridged) {
                commit(previous_ink);
                run_start = y;
            }
            previous_ink = y;
        }
        if (in_run) {
            commit(previous_ink);
        }
        if (best_length >= min_length) {
            candidates.push_back(ColumnRun{x, best_start, best_end});
        }
    }
    return candidates;
}

std::vector<StemGroup> group_columns(std::vector<ColumnRun> candidates, double deg) {
    std::vector<StemGroup> groups;
    if (candidates.empty()) {
        return groups;
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const ColumnRun& left, const ColumnRun& right) { return left.x < right.x; });
    const int merge_gap = px_of(rt::kStemColumnMergeDeg, deg);
    for (const ColumnRun& candidate : candidates) {
        if (!groups.empty()) {
            StemGroup& last = groups.back();
            const int overlap = std::min(last.bottom, candidate.bottom) -
                                std::max(last.top, candidate.top) + 1;
            const int shortest =
                std::min(last.bottom - last.top + 1, candidate.bottom - candidate.top + 1);
            if (candidate.x - last.x1 <= merge_gap && overlap > shortest / 2) {
                last.x1 = candidate.x;
                last.top = std::min(last.top, candidate.top);
                last.bottom = std::max(last.bottom, candidate.bottom);
                last.columns.push_back(candidate);
                continue;
            }
        }
        StemGroup group;
        group.x0 = candidate.x;
        group.x1 = candidate.x;
        group.top = candidate.top;
        group.bottom = candidate.bottom;
        group.columns.push_back(candidate);
        groups.push_back(std::move(group));
    }
    return groups;
}


}  // namespace

std::vector<StemCandidate> detect_stems(const rt::BinaryImage& no_lines,
                                        const StaffContext& staff) {
    std::vector<StemCandidate> stems;
    const int min_thickness = std::max(1, round_to_int(rt::kStemThicknessMinDeg * staff.deg));
    const double max_thickness = rt::kStemThicknessMaxDeg * staff.deg;
    const double min_length = rt::kStemLengthMinDeg * staff.deg;
    const double staff_height = staff.lines.back() - staff.lines.front();

    std::vector<StemGroup> groups = group_columns(column_candidates(no_lines, staff), staff.deg);
    stems.reserve(groups.size());
    for (StemGroup& group : groups) {
        const int group_width = group.x1 - group.x0 + 1;
        const int search_left = group.x0 - 3;
        const int search_right = group.x1 + 3;
        const int wide_limit =
            std::max(1, round_to_int(rt::kStemTrimWidthRatio * static_cast<double>(group_width)));
        int top = group.top;
        int bottom = group.bottom;
        // 从两端剪掉连着符头/横梁/加线的"宽行"，把长度还原成符干本身。
        while (top <= bottom) {
            int left = 0;
            int right = 0;
            if (!row_ink_span_in(no_lines, top, search_left, search_right, left, right) ||
                right - left + 1 <= wide_limit) {
                break;
            }
            ++top;
        }
        while (bottom >= top) {
            int left = 0;
            int right = 0;
            if (!row_ink_span_in(no_lines, bottom, search_left, search_right, left, right) ||
                right - left + 1 <= wide_limit) {
                break;
            }
            --bottom;
        }
        if (static_cast<double>(bottom - top + 1) < min_length) {
            continue;
        }
        // 厚度/斜率/中心 x 只用"窄行"：横梁行（横向跨度远大于符干宽）夹在行程中间时
        // 不能被当成符干的一部分（多层梁的两道梁之间会隔着白缝，端部裁剪停在那里）。
        std::vector<int> widths;
        double sum_y = 0.0;
        double sum_x = 0.0;
        double sum_yy = 0.0;
        double sum_yx = 0.0;
        int narrow_rows = 0;
        for (int y = top; y <= bottom; ++y) {
            int left = 0;
            int right = 0;
            if (!row_ink_span_in(no_lines, y, search_left, search_right, left, right)) {
                continue;
            }
            const int width = right - left + 1;
            if (width > wide_limit) {
                continue;
            }
            widths.push_back(width);
            const double row_center = (static_cast<double>(left) + static_cast<double>(right)) / 2.0;
            sum_y += y;
            sum_x += row_center;
            sum_yy += static_cast<double>(y) * y;
            sum_yx += static_cast<double>(y) * row_center;
            ++narrow_rows;
        }
        if (widths.empty()) {
            continue;
        }
        std::sort(widths.begin(), widths.end());
        const int thickness = widths[widths.size() / 2];
        if (thickness < min_thickness || static_cast<double>(thickness) > max_thickness) {
            continue;
        }
        double slope = 0.0;
        if (narrow_rows >= 3) {
            const double denominator =
                static_cast<double>(narrow_rows) * sum_yy - sum_y * sum_y;
            if (std::abs(denominator) > 1e-6) {
                slope = (static_cast<double>(narrow_rows) * sum_yx - sum_y * sum_x) /
                        denominator;
            }
        } else {
            continue;   // 窄行太少，判不出符干中心线，不猜
        }
        if (std::abs(slope) > rt::kStemSlopeMax) {
            continue;
        }
        // 小节线：长度接近谱表全高、且贴裁片左右缘。
        const bool tall = static_cast<double>(bottom - top + 1) >=
                          rt::kBarlineLengthRatio * staff_height;
        const double x_center = sum_x / static_cast<double>(narrow_rows);
        const bool near_edge = x_center < rt::kBarlineEdgeDeg * staff.deg ||
                               x_center > static_cast<double>(staff.width) -
                                              rt::kBarlineEdgeDeg * staff.deg;
        if (tall && near_edge) {
            continue;
        }
        StemCandidate stem;
        stem.x = x_center;
        stem.top = top;
        stem.bottom = bottom;
        stem.raw_top = group.top;
        stem.raw_bottom = group.bottom;
        stem.thickness = thickness;
        stems.push_back(std::move(stem));
    }
    // 超长竖线（>12 格）一定不是符干；6-12 格留到附着/横梁阶段再按证据裁决。
    std::vector<StemCandidate> kept;
    kept.reserve(stems.size());
    for (StemCandidate& stem : stems) {
        const double length = static_cast<double>(stem.bottom - stem.top + 1);
        if (length <= rt::kStemHeadedMaxLengthDeg * staff.deg) {
            kept.push_back(std::move(stem));
        }
    }
    return kept;
}

void attach_heads(std::vector<HeadCandidate>& heads, std::vector<StemCandidate>& stems,
                  const StaffContext& staff) {
    const double attach_dx = rt::kStemAttachDxDeg * staff.deg;
    const double attach_dy = rt::kStemAttachDyDeg * staff.deg;
    for (int head_index = 0; head_index < static_cast<int>(heads.size()); ++head_index) {
        HeadCandidate& head = heads[static_cast<std::size_t>(head_index)];
        const double head_x = rect_center_x(head.box);
        const double head_y = rect_center_y(head.box);
        int best_stem = -1;
        double best_cost = std::numeric_limits<double>::infinity();
        for (int stem_index = 0; stem_index < static_cast<int>(stems.size()); ++stem_index) {
            const StemCandidate& stem = stems[static_cast<std::size_t>(stem_index)];
            const double dx = std::abs(stem.x - head_x);
            if (dx > attach_dx) {
                continue;
            }
            if (head_y < static_cast<double>(stem.top) - attach_dy ||
                head_y > static_cast<double>(stem.bottom) + attach_dy) {
                continue;
            }
            const double dy = std::min(std::abs(static_cast<double>(stem.top) - head_y),
                                       std::abs(static_cast<double>(stem.bottom) - head_y));
            const double cost = dx * dx + dy * dy;
            if (cost < best_cost) {
                best_cost = cost;
                best_stem = stem_index;
            }
        }
        if (best_stem >= 0) {
            head.stem = best_stem;
            stems[static_cast<std::size_t>(best_stem)].heads.push_back(head_index);
        }
    }
    for (StemCandidate& stem : stems) {
        if (stem.heads.empty()) {
            continue;
        }
        double bottom_distance = std::numeric_limits<double>::infinity();
        double top_distance = std::numeric_limits<double>::infinity();
        for (const int head_index : stem.heads) {
            const double head_y = rect_center_y(heads[static_cast<std::size_t>(head_index)].box);
            bottom_distance =
                std::min(bottom_distance, std::abs(static_cast<double>(stem.bottom) - head_y));
            top_distance =
                std::min(top_distance, std::abs(static_cast<double>(stem.top) - head_y));
        }
        // 符头靠近符干下端 -> 符干朝上（自由端在上）；反之朝下。
        stem.direction_up = bottom_distance <= top_distance;
        stem.direction_known = true;
    }
}

}  // namespace aiaomr::measure::detail
