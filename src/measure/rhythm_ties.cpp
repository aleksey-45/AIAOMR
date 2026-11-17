// 连音弧（R-21）：相邻符头之间用二次曲线采样判弧线。同高相邻 = tie 候选（M3d 还要按
// 弦/品确认同音）；不同高 = slur，只记 evidence，不改时值/连音语义。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure::detail {

namespace rt = rhythm;

namespace {

// 一次二次弧线采样：返回命中率 0..1（两端各留 20%，避开符头本身和擦线带）。
double arc_hit(const rt::BinaryImage& no_lines, double x_start, double x_end, double y_base,
               int side, double curvature_deg, const StaffContext& staff) {
    const int radius = px_of(rt::kTieWindowDeg, staff.deg);
    const int samples = static_cast<int>(rt::kTieSamples);
    int hits = 0;
    int total = 0;
    for (int step = 0; step < samples; ++step) {
        const double t = (static_cast<double>(step) + 0.5) / static_cast<double>(samples);
        if (t < 0.20 || t > 0.80) {
            continue;
        }
        ++total;
        const double x = x_start + (x_end - x_start) * t;
        const double arc = 4.0 * t * (1.0 - t) * curvature_deg * staff.deg;
        const double y = y_base + static_cast<double>(side) * arc;
        const int column = round_to_int(x);
        const int row = round_to_int(y);
        if (column < 0 || row < 0 || column >= staff.width || row >= staff.height) {
            break;
        }
        bool hit = false;
        for (int dy = -radius; dy <= radius && !hit; ++dy) {
            const int py = row + dy;
            if (py < 0 || py >= staff.height) {
                continue;
            }
            for (int dx = -radius; dx <= radius; ++dx) {
                const int px = column + dx;
                if (px < 0 || px >= staff.width) {
                    continue;
                }
                if (no_lines.at(px, py) != 0) {
                    hit = true;
                    break;
                }
            }
        }
        if (hit) {
            ++hits;
        }
    }
    if (total <= 0) {
        return 0.0;
    }
    return static_cast<double>(hits) / static_cast<double>(total);
}

// 在两侧（-1 上 / +1 下）尝试一组曲率与基线偏移，返回最高命中率；到阈值即提前退出。
double best_arc_hit(const rt::BinaryImage& no_lines, const std::vector<HeadCandidate>& heads,
                    int head_a, int head_b, const StaffContext& staff) {
    const Rect& box_a = heads[static_cast<std::size_t>(head_a)].box;
    const Rect& box_b = heads[static_cast<std::size_t>(head_b)].box;
    const double x1 = rect_center_x(box_a);
    const double x2 = rect_center_x(box_b);
    if (x2 - x1 < rt::kTieMinGapDeg * staff.deg ||
        x2 - x1 > rt::kTieMaxGapDeg * staff.deg) {
        return 0.0;
    }
    const double y_base = rect_center_y(box_a);
    double best = 0.0;
    for (const int side : {-1, 1}) {
        for (double curvature = rt::kTieCurvatureMinDeg;
             curvature <= rt::kTieCurvatureMaxDeg + 1e-9;
             curvature += rt::kTieCurvatureStepDeg) {
            for (double offset = rt::kTieBaseOffsetMinDeg;
                 offset <= rt::kTieBaseOffsetMaxDeg + 1e-9;
                 offset += rt::kTieBaseOffsetStepDeg) {
                const double base = y_base + static_cast<double>(side) * offset * staff.deg;
                best = std::max(best, arc_hit(no_lines, x1, x2, base, side, curvature, staff));
                if (best >= rt::kTieMinHit) {
                    return best;
                }
            }
        }
    }
    return best;
}

}  // namespace

std::vector<TieCandidate> detect_tie_candidates(const rt::BinaryImage& no_lines,
                                                const StaffContext& staff,
                                                const std::vector<HeadCandidate>& heads,
                                                std::vector<Evidence>& evidence) {
    std::vector<TieCandidate> ties;
    if (heads.size() < 2) {
        return ties;
    }
    std::vector<int> order(heads.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&heads](int left, int right) {
        const double dx = rect_center_x(heads[static_cast<std::size_t>(left)].box) -
                          rect_center_x(heads[static_cast<std::size_t>(right)].box);
        if (std::abs(dx) > 1e-9) {
            return dx < 0;
        }
        return rect_center_y(heads[static_cast<std::size_t>(left)].box) <
               rect_center_y(heads[static_cast<std::size_t>(right)].box);
    });
    std::vector<bool> tied(heads.size(), false);
    std::vector<bool> slur_marked(heads.size(), false);
    for (std::size_t position = 0; position < order.size(); ++position) {
        const int head_index = order[position];
        if (tied[static_cast<std::size_t>(head_index)]) {
            continue;
        }
        const Rect& box_a = heads[static_cast<std::size_t>(head_index)].box;
        const double x_a = rect_center_x(box_a);
        const double y_a = rect_center_y(box_a);
        for (std::size_t later = position + 1; later < order.size(); ++later) {
            const int other = order[later];
            const Rect& box_b = heads[static_cast<std::size_t>(other)].box;
            const double gap = rect_center_x(box_b) - x_a;
            if (gap > rt::kTieMaxGapDeg * staff.deg) {
                break;
            }
            if (gap < rt::kTieMinGapDeg * staff.deg) {
                continue;
            }
            const double dy = std::abs(rect_center_y(box_b) - y_a);
            if (dy <= rt::kTieDyDeg * staff.deg) {
                if (tied[static_cast<std::size_t>(other)]) {
                    continue;
                }
                const double score = best_arc_hit(no_lines, heads, head_index, other, staff);
                if (score >= rt::kTieMinHit) {
                    tied[static_cast<std::size_t>(head_index)] = true;
                    tied[static_cast<std::size_t>(other)] = true;
                    ties.push_back(TieCandidate{head_index, other, score});
                    break;
                }
                continue;
            }
            if (dy <= rt::kSlurMaxDyDeg * staff.deg) {
                const double score = best_arc_hit(no_lines, heads, head_index, other, staff);
                if (score >= rt::kSlurMinHit) {
                    slur_marked[static_cast<std::size_t>(head_index)] = true;
                    slur_marked[static_cast<std::size_t>(other)] = true;
                }
            }
        }
    }
    for (std::size_t index = 0; index < heads.size(); ++index) {
        if (slur_marked[index]) {
            evidence.push_back(Evidence{"slur", heads[index].box, 0.40});
        }
    }
    return ties;
}

}  // namespace aiaomr::measure::detail
