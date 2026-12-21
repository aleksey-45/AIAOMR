#include "slide_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../staff_common.hpp"

// staff slide × connector 融合：语义见 slide_scan.hpp 的声明与计划 §2/§3.3。
// 纯几何/下标运算，不读像素；坐标已在裁片帧。
namespace aiaomr::measure::detail::staff {
namespace {

using PairKey = std::pair<int, int>;

// slide 框/弧框重合比下限：≥该比例视为同一墨迹（防止把弧片段当 slide 融合）。
constexpr double kSameInkOverlapRatio = 0.6;
// slide 端点/中点到弧折线的距离容差：实测弧端残片 3.6–5.0px（0.25deg≈6px@deg24）。
constexpr double kSameInkToleranceDeg = 0.25;
// 链上“下一符头在右侧”的坐标 epsilon：0.05deg（deg24≈1.2px），只是 x 顺序比较；
// 用 deg 比例而非固定 px。
constexpr double kChainXEpsilonDeg = 0.05;

// 点到线段的距离。
double point_segment_distance(const common::PointF& point, const common::PointF& a,
                              const common::PointF& b) {
    const double dx = static_cast<double>(b.x) - a.x;
    const double dy = static_cast<double>(b.y) - a.y;
    const double length2 = dx * dx + dy * dy;
    double t = 0.0;
    if (length2 > 1e-9) {
        t = ((static_cast<double>(point.x) - a.x) * dx +
             (static_cast<double>(point.y) - a.y) * dy) /
            length2;
        t = std::clamp(t, 0.0, 1.0);
    }
    const double px = static_cast<double>(a.x) + t * dx;
    const double py = static_cast<double>(a.y) + t * dy;
    return std::hypot(static_cast<double>(point.x) - px, static_cast<double>(point.y) - py);
}

double point_polyline_distance(const common::PointF& point,
                               const std::vector<common::PointF>& polyline) {
    if (polyline.empty()) {
        return 1e18;
    }
    double best = 1e18;
    for (std::size_t index = 1; index < polyline.size(); ++index) {
        best = std::min(best, point_segment_distance(point, polyline[index - 1], polyline[index]));
    }
    if (polyline.size() == 1) {
        best = std::hypot(static_cast<double>(point.x) - polyline.front().x,
                          static_cast<double>(point.y) - polyline.front().y);
    }
    return best;
}

// slide 线与弧是否基本同墨：框高度重合，或 slide 的端点/中点贴着弧折线。
bool same_ink(const StaffSlide& slide, const ConnectorMark& arc, double deg) {
    if (rect_overlap_ratio(slide.box, arc.box) >= kSameInkOverlapRatio) {
        return true;
    }
    if (slide.points.size() < 2 || arc.points.empty()) {
        return false;
    }
    const common::PointF middle{(slide.points.front().x + slide.points.back().x) / 2.0f,
                                (slide.points.front().y + slide.points.back().y) / 2.0f};
    // 实测弧端残片被误检成单侧斜线时，其端点/中点距弧折线 3.6–5.0px；0.25deg≈6px
    // 覆盖该误差带，同时真单侧斜线与邻近弧的间距远大于此（v4 单侧 bar12/24 无近弧）。
    const double tolerance = kSameInkToleranceDeg * deg;
    return point_polyline_distance(slide.points.front(), arc.points) <= tolerance ||
           point_polyline_distance(slide.points.back(), arc.points) <= tolerance ||
           point_polyline_distance(middle, arc.points) <= tolerance;
}

StaffSlidePair make_pair(StaffSlidePairKind kind, const StaffSlide& slide) {
    StaffSlidePair pair;
    pair.kind = kind;
    pair.from_head = slide.from_head;
    pair.to_head = slide.to_head;
    pair.slide_box = slide.box;
    pair.slide_points = slide.points;
    return pair;
}

} // namespace

void fuse_staff_slide_pairs(std::vector<StaffSlide>& slides, const std::vector<NoteHead>& heads,
                            double deg, std::vector<ConnectorMark>& connectors,
                            std::vector<StaffSlidePair>& out, std::vector<Warning>& warnings) {
    out.clear();
    const int head_count = static_cast<int>(heads.size());

    // 1) 两端都有 head、不同 head、且左→右 的 raw slides 才是 pair 候选。
    std::map<PairKey, std::vector<std::size_t>> by_pair;
    for (std::size_t index = 0; index < slides.size(); ++index) {
        const StaffSlide& slide = slides[index];
        if (slide.from_head < 0 || slide.to_head < 0 || slide.from_head == slide.to_head ||
            slide.from_head >= head_count || slide.to_head >= head_count) {
            continue;
        }
        if (heads[static_cast<std::size_t>(slide.from_head)].cx >=
            heads[static_cast<std::size_t>(slide.to_head)].cx) {
            continue;
        }
        by_pair[{slide.from_head, slide.to_head}].push_back(index);
    }

    // 2) 同一 pair 多条候选：同一墨迹（框高度重合）只留面积最大的一条；不同墨迹=歧义，不输出。
    std::map<PairKey, std::size_t> usable;
    for (const auto& entry : by_pair) {
        const std::vector<std::size_t>& candidates = entry.second;
        if (candidates.size() == 1) {
            usable[entry.first] = candidates.front();
            continue;
        }
        std::size_t kept = candidates.front();
        for (const std::size_t index : candidates) {
            if (slides[index].box.area() > slides[kept].box.area()) {
                kept = index;
            }
        }
        bool ambiguous = false;
        for (const std::size_t index : candidates) {
            if (index == kept) {
                continue;
            }
            if (rect_overlap_ratio(slides[index].box, slides[kept].box) < kSameInkOverlapRatio) {
                ambiguous = true;
                break;
            }
        }
        if (ambiguous) {
            warnings.push_back(Warning{
                "slide_pair_ambiguous",
                "measure staff: 符头对 " + std::to_string(entry.first.first) + "->" +
                    std::to_string(entry.first.second) + " 有 " +
                    std::to_string(candidates.size()) + " 条不同墨迹的 slide 候选，歧义不输出 pair",
                std::nullopt});
            continue;
        }
        warnings.push_back(Warning{"slide_pair_duplicate",
                                   "measure staff: 符头对 " + std::to_string(entry.first.first) +
                                       "->" + std::to_string(entry.first.second) + " 重复检出 " +
                                       std::to_string(candidates.size()) +
                                       " 条同一墨迹 slide，只保留 1 条",
                                   std::nullopt});
        usable[entry.first] = kept;
    }

    // 3) tie 优先：同音高相邻符头的 tie 弧命中时清空该端点对的 slide（不进任何 pair）。
    std::set<PairKey> tie_pairs;
    for (const ConnectorMark& connector : connectors) {
        if (connector.kind == "tie" && connector.from_head >= 0 && connector.to_head >= 0) {
            tie_pairs.insert({connector.from_head, connector.to_head});
        }
    }
    for (auto it = usable.begin(); it != usable.end();) {
        if (tie_pairs.count(it->first) != 0) {
            it = usable.erase(it);
        } else {
            ++it;
        }
    }

    // 4) 弧 → 连续 slide 链：从弧起点逐条走 slide pair，恰好走到弧终点才算融合。
    //    一个弧墨迹只归一个 head 对（connector scan 已按连通墨迹去重）；一个 slide 只归一个弧。
    std::map<int, std::vector<int>> outgoing;
    for (const auto& entry : usable) {
        outgoing[entry.first.first].push_back(entry.first.second);
    }
    auto slide_index_for = [&usable](int from, int to) -> std::size_t {
        const auto it = usable.find({from, to});
        return it == usable.end() ? static_cast<std::size_t>(-1) : it->second;
    };

    std::set<std::size_t> consumed_slides;
    std::set<std::size_t> consumed_arcs;
    std::vector<StaffSlidePair> legato;
    const double x_epsilon = kChainXEpsilonDeg * deg;
    for (std::size_t arc_index = 0; arc_index < connectors.size(); ++arc_index) {
        const ConnectorMark& arc = connectors[arc_index];
        if (arc.kind != "slur" || arc.from_head < 0 || arc.to_head < 0 ||
            arc.from_head >= head_count || arc.to_head >= head_count ||
            arc.from_head == arc.to_head) {
            continue;
        }
        const double arc_x0 = heads[static_cast<std::size_t>(arc.from_head)].cx;
        const double arc_x1 = heads[static_cast<std::size_t>(arc.to_head)].cx;
        if (arc_x1 <= arc_x0 + x_epsilon) {
            continue;
        }
        std::vector<std::pair<int, int>> chain;
        bool failed = false;
        int current = arc.from_head;
        std::set<int> visited;
        while (current != arc.to_head) {
            if (!visited.insert(current).second) {
                failed = true;
                break;
            }
            std::vector<int> next_heads;
            const auto it = outgoing.find(current);
            if (it != outgoing.end()) {
                for (const int next : it->second) {
                    const double next_x = heads[static_cast<std::size_t>(next)].cx;
                    const double current_x = heads[static_cast<std::size_t>(current)].cx;
                    if (next_x > current_x + x_epsilon && next_x <= arc_x1 + x_epsilon) {
                        next_heads.push_back(next);
                    }
                }
            }
            if (next_heads.size() != 1) {
                failed = true;
                break;
            }
            const int next = next_heads.front();
            chain.emplace_back(current, next);
            current = next;
            if (chain.size() > heads.size()) {
                failed = true;
                break;
            }
        }
        if (failed || chain.empty()) {
            continue;
        }
        // 弧坐标范围也要覆盖整条链（避免弧只盖住一部分却把链上 slide 全升成 legato）。
        if (heads[static_cast<std::size_t>(chain.back().second)].cx > arc_x1 + x_epsilon) {
            continue;
        }
        // 一对一：链上任一 slide 已被别的弧消费 → 歧义，不融合。
        bool conflict = false;
        for (const auto& step : chain) {
            const std::size_t slide_index = slide_index_for(step.first, step.second);
            if (slide_index == static_cast<std::size_t>(-1) ||
                consumed_slides.count(slide_index) != 0) {
                conflict = true;
                break;
            }
        }
        if (conflict) {
            continue;
        }
        // 两份不同墨迹：slide 落在弧墨迹上视作 slide 误检，整条链不升级，且该 slide 不进 pair。
        bool misdetected = false;
        for (const auto& step : chain) {
            const std::size_t slide_index = slide_index_for(step.first, step.second);
            if (same_ink(slides[slide_index], arc, deg)) {
                misdetected = true;
                consumed_slides.insert(slide_index);
            }
        }
        if (misdetected) {
            warnings.push_back(Warning{
                "slide_on_arc_ink",
                "measure staff: slide 候选与连音弧墨迹重合（符头 " + std::to_string(arc.from_head) +
                    "->" + std::to_string(arc.to_head) + "），视作 slide 误检，不升级为 legato",
                arc.box});
            continue;
        }
        for (const auto& step : chain) {
            const std::size_t slide_index = slide_index_for(step.first, step.second);
            StaffSlidePair pair = make_pair(StaffSlidePairKind::kLegatoSlide, slides[slide_index]);
            pair.arc_box = arc.box;
            pair.arc_points = arc.points;
            legato.push_back(std::move(pair));
            consumed_slides.insert(slide_index);
        }
        consumed_arcs.insert(arc_index);
    }

    // 5) 剩余未消费的 slide 候选：与任意弧墨迹重合的仍视作误检丢弃；其余为 shift_slide。
    std::vector<StaffSlidePair> result = std::move(legato);
    for (const auto& entry : usable) {
        const std::size_t slide_index = entry.second;
        if (consumed_slides.count(slide_index) != 0) {
            continue;
        }
        bool misdetected = false;
        for (const ConnectorMark& arc : connectors) {
            if (arc.from_head < 0 || arc.to_head < 0) {
                continue;
            }
            if (same_ink(slides[slide_index], arc, deg)) {
                misdetected = true;
                break;
            }
        }
        if (misdetected) {
            warnings.push_back(Warning{"slide_on_arc_ink",
                                       "measure staff: slide 候选（符头 " +
                                           std::to_string(entry.first.first) + "->" +
                                           std::to_string(entry.first.second) +
                                           "）与连音弧墨迹重合，视作 slide 误检，不输出 shift",
                                       slides[slide_index].box});
            continue;
        }
        result.push_back(make_pair(StaffSlidePairKind::kShiftSlide, slides[slide_index]));
    }

    // 6) 已融合的弧从 connectors 移除；slide_pairs 排序。
    // 单侧 slide 若与任何连音弧墨迹重合，也是弧/符干残迹被误检成单侧斜线：剔除出 slides。
    {
        std::vector<StaffSlide> kept;
        kept.reserve(slides.size());
        for (const StaffSlide& slide : slides) {
            const bool single_sided =
                slide.from_head < 0 || slide.to_head < 0 || slide.from_head == slide.to_head;
            bool on_arc = false;
            if (single_sided) {
                for (const ConnectorMark& arc : connectors) {
                    if (arc.from_head < 0 || arc.to_head < 0) {
                        continue;
                    }
                    if (same_ink(slide, arc, deg)) {
                        on_arc = true;
                        break;
                    }
                }
            }
            if (!on_arc) {
                kept.push_back(slide);
            }
        }
        slides = std::move(kept);
    }
    std::vector<ConnectorMark> remaining;
    remaining.reserve(connectors.size());
    for (std::size_t index = 0; index < connectors.size(); ++index) {
        if (consumed_arcs.count(index) == 0) {
            remaining.push_back(connectors[index]);
        }
    }
    connectors = std::move(remaining);
    std::sort(result.begin(), result.end(),
              [](const StaffSlidePair& left, const StaffSlidePair& right) {
                  if (left.from_head != right.from_head) {
                      return left.from_head < right.from_head;
                  }
                  return left.to_head < right.to_head;
              });
    out = std::move(result);
}

} // namespace aiaomr::measure::detail::staff
