// 休止字形检测（R-19）：去谱线后按连通域 + 碎片合并 + 尺寸/形状/贴线分类。
// 只交字形类别与 bbox，不判时值；多小节休止条（bar）先判。认不准给 unknown（上层 abstain）。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure::detail {

namespace rt = rhythm;

namespace {

// 钩数：最左墨迹相对主体左缘凸出 >= 0.30 格的连续行段数（旧 rests.py 口径）。
int count_hook_bands(const rt::Component& glyph, double deg) {
    std::vector<int> left_edges(static_cast<std::size_t>(glyph.height()), -1);
    for (int y = 0; y < glyph.height(); ++y) {
        int left = 0;
        int right = 0;
        if (glyph.row_span(glyph.y0 + y, left, right)) {
            left_edges[static_cast<std::size_t>(y)] = left;
        }
    }
    std::vector<int> present;
    for (const int edge : left_edges) {
        if (edge >= 0) {
            present.push_back(edge);
        }
    }
    if (present.empty()) {
        return 0;
    }
    std::sort(present.begin(), present.end());
    const int body = present[present.size() / 2];
    const int limit = body - px_of(rt::kRestHookProtrudeDeg, deg);
    int bands = 0;
    int last_row = -1000;
    for (int y = 0; y < glyph.height(); ++y) {
        const int edge = left_edges[static_cast<std::size_t>(y)];
        if (edge < 0 || edge >= limit) {
            continue;
        }
        if (y - last_row > rt::kRestHookRowGapPx) {
            ++bands;
        }
        last_row = y;
    }
    return bands;
}

// 字形里是否有"符干"式的竖直长笔画（有则不是休止；八分音符的符头+干+尾会被连成一块）。
// 判据（旧 rests.py 口径）：连续 >=3 列、每列墨迹（<=0.60 格间隙合并后）占块高 >=80%，
// 且相邻列的行程首尾都只差 <=1 px —— 斜笔画/弯钩每列行程会上下错开，不会被当成符干。
bool has_vertical_stroke(const rt::Component& glyph, double deg) {
    const int gap_limit = px_of(rt::kRestVerticalStrokeBridgeDeg, deg);
    int streak = 0;
    int previous_start = -1000;
    int previous_end = -1000;
    for (int x = 0; x < glyph.width(); ++x) {
        std::vector<int> rows;
        for (int y = 0; y < glyph.height(); ++y) {
            if (glyph.at(glyph.x0 + x, glyph.y0 + y) != 0) {
                rows.push_back(y);
            }
        }
        if (rows.empty()) {
            streak = 0;
            continue;
        }
        int best_start = rows.front();
        int best_end = rows.front();
        int start = rows.front();
        int previous = rows.front();
        for (std::size_t index = 1; index < rows.size(); ++index) {
            if (rows[index] - previous > gap_limit) {
                if (previous - start > best_end - best_start) {
                    best_start = start;
                    best_end = previous;
                }
                start = rows[index];
            }
            previous = rows[index];
        }
        if (previous - start > best_end - best_start) {
            best_start = start;
            best_end = previous;
        }
        const int longest = best_end - best_start + 1;
        if (static_cast<double>(longest) <
            rt::kRestVerticalStrokeFillMin * static_cast<double>(glyph.height())) {
            streak = 0;
            continue;
        }
        if (streak > 0 && std::abs(best_start - previous_start) <= 1 &&
            std::abs(best_end - previous_end) <= 1) {
            ++streak;
        } else {
            streak = 1;
        }
        previous_start = best_start;
        previous_end = best_end;
    }
    return streak >= rt::kRestVerticalStrokeMinColumns;
}

double nearest_line_distance(double y, double line) {
    return std::abs(y - line);
}

}  // namespace

int rest_duration_ticks(RestKind kind, int ticks_per_beat, int bar_ticks) {
    switch (kind) {
        case RestKind::kWhole:
        case RestKind::kBar:
            return bar_ticks;
        case RestKind::kHalf:
            return ticks_per_beat * 2;
        case RestKind::kQuarter:
            return ticks_per_beat;
        case RestKind::kEighth:
            return ticks_per_beat / 2;
        case RestKind::kSixteenth:
            return ticks_per_beat / 4;
        case RestKind::kThirtySecond:
            return ticks_per_beat / 8;
        case RestKind::kUnknown:
        default:
            return 0;
    }
}

std::vector<RestCandidate> detect_rests(const rt::BinaryImage& no_lines,
                                        const StaffContext& staff) {
    std::vector<RestCandidate> rests;
    std::vector<rt::Component> components = rt::connected_components(no_lines, staff.rest_band);
    std::vector<rt::Component> filtered;
    filtered.reserve(components.size());
    for (rt::Component& component : components) {
        if (component.area < 4) {
            continue;
        }
        filtered.push_back(std::move(component));
    }
    std::vector<rt::Component> merged =
        merge_fragments(std::move(filtered), rt::kRestFragmentOverlapRatio,
                        px_of(rt::kRestFragmentGapDeg, staff.deg));

    const double middle_line = staff.lines[staff.lines.size() / 2];
    const double top_line = staff.lines.front();
    const double bottom_line = staff.lines.back();
    const double hang_line = staff.lines[staff.lines.size() / 2 - 1];
    for (const rt::Component& glyph : merged) {
        const Rect box_fill{glyph.x0, glyph.y0, glyph.width(), glyph.height()};
        const double width_deg = glyph.width() / staff.deg;
        const double height_deg = glyph.height() / staff.deg;
        const double area_deg2 = glyph.area / (staff.deg * staff.deg);
        const double fill = component_fill_in_box(glyph, box_fill, staff);
        const double aspect = width_deg / std::max(height_deg, 1e-6);
        // 休止字形都在五线之内（外边再放宽 0.30 格）：谱表上方的印刷号/计数大字不是休止。
        if (glyph.y0 < top_line - rt::kRestInsidePadDeg * staff.deg ||
            glyph.y1 > bottom_line + rt::kRestInsidePadDeg * staff.deg) {
            continue;
        }
        const Rect box{glyph.x0, glyph.y0, glyph.width(), glyph.height()};
        // 多小节休止条：贯穿 >=50% 裁片宽、高 <=2.5 格。
        if (width_deg >= rt::kRestBarWidthRatio * staff.width / staff.deg &&
            height_deg <= rt::kRestBarHeightMaxDeg) {
            const double centre = rect_center_y(box);
            if (centre >= top_line && centre <= bottom_line) {
                RestCandidate rest;
                rest.box = box;
                rest.kind = RestKind::kBar;
                rest.confidence = std::min(1.0, fill);
                rests.push_back(rest);
                continue;
            }
        }
        // 矩形休止（全/二分）：先判，因为只有 0.5 格高，低于一般休止的字形下限。
        if (width_deg >= rt::kRestRectWidthMinDeg && width_deg <= rt::kRestRectWidthMaxDeg &&
            height_deg >= rt::kRestRectHeightMinDeg &&
            height_deg <= rt::kRestRectHeightMaxDeg && fill >= rt::kRestRectFillMin &&
            aspect >= rt::kRestRectAspectMin) {
            RestCandidate rest;
            rest.box = box;
            if (nearest_line_distance(static_cast<double>(glyph.y1), middle_line) <=
                rt::kRestLineSnapDeg * staff.deg) {
                rest.kind = RestKind::kHalf;   // 坐在第三线 = 二分休止
                rest.confidence = std::min(1.0, fill);
                rests.push_back(rest);
                continue;
            }
            if (nearest_line_distance(static_cast<double>(glyph.y0), hang_line) <=
                rt::kRestLineSnapDeg * staff.deg) {
                rest.kind = RestKind::kWhole;   // 挂在第四线（自下而上）= 全休止
                rest.confidence = std::min(1.0, fill);
                rests.push_back(rest);
                continue;
            }
            continue;
        }
        if (area_deg2 < rt::kRestMinAreaDeg2) {
            continue;
        }
        if (height_deg < rt::kRestHeightMinDeg || width_deg < rt::kRestWidthMinDeg) {
            continue;
        }
        // 有竖直长笔画 = 符干/带干的符号（八分音符的头+干+尾），不是休止。四分休止的
        // 竖长折线本身列行程也可能很长，不靠这条排除；它由"与符头候选交叉裁决"兜住。
        const bool squiggle = height_deg >= rt::kRestSquiggleHeightMinDeg &&
                              height_deg / std::max(width_deg, 1e-6) >=
                                  rt::kRestQuarterAspectMin;
        if (!squiggle && has_vertical_stroke(glyph, staff.deg)) {
            continue;
        }
        if (height_deg > rt::kRestHeightMaxDeg || width_deg > rt::kRestWidthMaxDeg) {
            continue;
        }
        RestCandidate rest;
        rest.box = box;
        if (squiggle) {
            rest.kind = RestKind::kQuarter;
            rest.confidence = 0.85;
            rest.ambiguous = true;
        } else {
            const int hooks = count_hook_bands(glyph, staff.deg);
            if (hooks == 1) {
                rest.kind = RestKind::kEighth;
                rest.confidence = 0.80;
                rest.ambiguous = true;
            } else if (hooks == 2) {
                rest.kind = RestKind::kSixteenth;
                rest.confidence = 0.75;
                rest.ambiguous = true;
            } else if (hooks == 3) {
                rest.kind = RestKind::kThirtySecond;
                rest.confidence = 0.70;
                rest.ambiguous = true;
            } else if (width_deg >= rt::kRestUnknownMinWidthDeg) {
                rest.kind = RestKind::kUnknown;
                rest.confidence = 0.30;
                rest.ambiguous = true;
            } else {
                continue;
            }
        }
        rests.push_back(rest);
    }
    std::sort(rests.begin(), rests.end(),
              [](const RestCandidate& left, const RestCandidate& right) {
                  return rect_center_x(left.box) < rect_center_x(right.box);
              });
    // 同一字形可能同时命中多个候选（多小节休止条的两端竖衬线、被切成碎块的钩形休止）。
    // 重叠时保留类别更确定的一个，避免同一小节被算两次休止时值。
    const auto priority = [](RestKind kind) {
        switch (kind) {
            case RestKind::kBar:
                return 6;
            case RestKind::kWhole:
            case RestKind::kHalf:
                return 5;
            case RestKind::kQuarter:
                return 4;
            case RestKind::kEighth:
                return 3;
            case RestKind::kSixteenth:
                return 2;
            case RestKind::kThirtySecond:
                return 1;
            case RestKind::kUnknown:
            default:
                return 0;
        }
    };
    std::vector<RestCandidate> kept;
    kept.reserve(rests.size());
    for (const RestCandidate& rest : rests) {
        bool overlapping = false;
        for (RestCandidate& existing : kept) {
            if (!rects_intersect(existing.box, rest.box)) {
                continue;
            }
            const int existing_priority = priority(existing.kind);
            const int rest_priority = priority(rest.kind);
            if (rest_priority > existing_priority ||
                (rest_priority == existing_priority && rest.box.area() > existing.box.area())) {
                existing = rest;
            }
            overlapping = true;
            break;
        }
        if (!overlapping) {
            kept.push_back(rest);
        }
    }
    return kept;
}

}  // namespace aiaomr::measure::detail
