// 附点检测（R-18）：符头/休止右侧的小实心圆点；只做"哪个锚点右边有一个点"，
// 点在锚点左侧（断音/装饰）不算。与符头/符干/横梁/符尾墨迹相交的候选丢弃。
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

std::vector<DotCandidate> detect_dots(const rt::BinaryImage& no_lines,
                                      const StaffContext& staff,
                                      const std::vector<HeadCandidate>& heads,
                                      const std::vector<RestCandidate>& rests,
                                      const std::vector<StemCandidate>& stems,
                                      const std::vector<BeamSegment>& beams) {
    std::vector<DotCandidate> dots;
    std::vector<Rect> forbidden;
    forbidden.reserve(heads.size() + rests.size() + stems.size() + beams.size());
    for (const HeadCandidate& head : heads) {
        forbidden.push_back(head.box);
    }
    for (const RestCandidate& rest : rests) {
        forbidden.push_back(rest.box);
    }
    for (const StemCandidate& stem : stems) {
        forbidden.push_back(Rect{static_cast<int>(std::floor(stem.x)) - stem.thickness,
                                 stem.raw_top, 2 * stem.thickness + 1,
                                 stem.raw_bottom - stem.raw_top + 1});
        if (stem.flag_hooks > 0) {
            forbidden.push_back(stem.flag_box);
        }
    }
    for (const BeamSegment& beam : beams) {
        forbidden.push_back(beam.box);
    }
    const int clear_px = px_of(rt::kDotClearDeg, staff.deg);
    const double min_area = rt::kDotMinAreaDeg2 * staff.deg * staff.deg;
    const double max_area = rt::kDotMaxAreaDeg2 * staff.deg * staff.deg;
    const double min_side = rt::kDotMinSideDeg * staff.deg;
    const double max_side = rt::kDotMaxSideDeg * staff.deg;

    std::vector<rt::Component> components = rt::connected_components(no_lines, staff.head_band);
    for (const rt::Component& component : components) {
        if (component.area < 4) {
            continue;
        }
        const Rect box{component.x0, component.y0, component.width(), component.height()};
        const double width = static_cast<double>(box.width);
        const double height = static_cast<double>(box.height);
        if (static_cast<double>(component.area) < min_area ||
            static_cast<double>(component.area) > max_area) {
            continue;
        }
        if (width > max_side || height > max_side || std::min(width, height) < min_side) {
            continue;
        }
        const double aspect = width / std::max(height, 1e-6);
        if (aspect < rt::kDotAspectMin || aspect > rt::kDotAspectMax) {
            continue;
        }
        if (component.fill() < rt::kDotFillMin) {
            continue;
        }
        bool blocked = false;
        for (const Rect& rect : forbidden) {
            if (rects_intersect(box, rect_expand(rect, clear_px))) {
                blocked = true;
                break;
            }
        }
        if (blocked) {
            continue;
        }
        DotCandidate dot;
        dot.box = box;
        double best_dx = std::numeric_limits<double>::infinity();
        const double dot_x = rect_center_x(box);
        const double dot_y = rect_center_y(box);
        for (int head_index = 0; head_index < static_cast<int>(heads.size()); ++head_index) {
            const Rect& head_box = heads[static_cast<std::size_t>(head_index)].box;
            const double dx = dot_x - static_cast<double>(head_box.x1());
            if (dx < rt::kDotDxMinDeg * staff.deg || dx > rt::kDotDxMaxDeg * staff.deg) {
                continue;
            }
            if (std::abs(dot_y - rect_center_y(head_box)) > rt::kDotDyDeg * staff.deg) {
                continue;
            }
            if (dx < best_dx) {
                best_dx = dx;
                dot.anchor_head = head_index;
                dot.anchor_rest = -1;
            }
        }
        for (int rest_index = 0; rest_index < static_cast<int>(rests.size()); ++rest_index) {
            const Rect& rest_box = rests[static_cast<std::size_t>(rest_index)].box;
            const double dx = dot_x - static_cast<double>(rest_box.x1());
            if (dx < rt::kDotDxMinDeg * staff.deg || dx > rt::kDotDxMaxDeg * staff.deg) {
                continue;
            }
            if (dot_y < static_cast<double>(rest_box.y) - rt::kDotRestDyPadDeg * staff.deg ||
                dot_y > static_cast<double>(rest_box.y1()) +
                            rt::kDotRestDyPadDeg * staff.deg) {
                continue;
            }
            if (dx < best_dx) {
                best_dx = dx;
                dot.anchor_head = -1;
                dot.anchor_rest = rest_index;
            }
        }
        if (dot.anchor_head >= 0 || dot.anchor_rest >= 0) {
            dots.push_back(dot);
        }
    }
    return dots;
}

}  // namespace aiaomr::measure::detail
