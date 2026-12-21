#include "slide_scan.hpp"
#include "geometry.hpp"
#include "slide_lines.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

// staff 侧滑音斜线：整格一次候选化，再让端点贴符头。
//   1) 在 clean（去谱线/符干/梁/尾）上抹掉符头与临时记号框，整格做一次 8 连通域与直线拟合；
//      尺寸/填充率/平均厚度/角度/90 分位残差都沿用 StaffSymbolOptions::Slides 的判据；
//   2) 共线残段（被谱线/♯ 切断）整格合并一次；
//   3) 每条线的左右端点分别用 x 索引找局部符头候选：
//      - 两端不同符头、左→右、面对面间隙/最短长度合格 → pair 候选；
//      - 只有一端/同一端贴头 → single；
//      - 同一 pair 多条同墨取残差最小者；pair 框重叠去重，最便宜者优先。
// 不再按符头对切 ROI，也没有单独的“单侧扫描/对引导扫描”两套逻辑。
// 所有坐标是 staff 裁片像素；长度/间隙单位 deg（五线间距）。
namespace aiaomr::measure::detail::staff {
namespace {

// 单侧斜线端点只补 1deg 内的缺口（实测 v4 延长量 ≤3px）；旧 4deg 会把小残片走成长假斜线。
constexpr double kSingleExtendDeg = 1.0;
// pair 滑线端点距两符头相对面的最大缺口：v4 实测 0–0.6deg、night ~0.7deg；1.33deg 的
// ♯ 截断残段也需通过，故取 2.0deg；只贴一侧的短碎片缺口 ≥2.7deg。
constexpr double kPairFaceGapDeg = 2.0;
// 距已检出临时记号框该距离以内（0.5deg）的短滑线残段是“被字形截断”，允许短于 pair 最小长度。
constexpr double kAccidentalGapDeg = 0.5;
// 同一段墨迹的 pair 候选框重合比下限（多符头容差重叠时只留一条）。
constexpr double kPairDuplicateOverlapRatio = 0.6;

struct EndpointHead {
    int index{-1};
    double cost{0.0};
};

double box_distance(const NoteHead& head, const common::PointF& point) {
    const auto [dx, dy] = head_point_gap(head, point);
    return std::hypot(dx, dy);
}

double accidental_gap(const common::Rect& box, const std::vector<Accidental>& accidentals) {
    double best = 1e18;
    for (const Accidental& accidental : accidentals) {
        const double dx = std::max({static_cast<double>(accidental.box.x) - box.x1(),
                                    static_cast<double>(box.x) - accidental.box.x1(), 0.0});
        const double dy = std::max({static_cast<double>(accidental.box.y) - box.y1(),
                                    static_cast<double>(box.y) - accidental.box.y1(), 0.0});
        best = std::min(best, std::hypot(dx, dy));
    }
    return best;
}

// 端点附近满足 Slides.head_gap_* 的符头；窗口由 head_gap_x 与最大头半宽推出。
std::vector<EndpointHead> endpoint_heads(const std::vector<NoteHead>& heads, const HeadIndex& index,
                                         const common::PointF& point, double deg,
                                         const StaffSymbolOptions::Slides& options) {
    const double max_dx = options.head_gap_x_deg * deg;
    const double max_dy = options.head_gap_y_deg * deg;
    std::vector<EndpointHead> out;
    for (const int head_index : index.near_x(point.x, index.max_half_width() + max_dx)) {
        const NoteHead& head = heads[static_cast<std::size_t>(head_index)];
        const auto [dx, dy] = head_point_gap(head, point);
        if (dx > max_dx || dy > max_dy) {
            continue;
        }
        out.push_back(EndpointHead{head_index, std::hypot(dx, dy)});
    }
    return out;
}

// 单侧路径用的最近头：沿用宽 head_gap 口径，按 gap 平方选最近；并列取较小下标。
int nearest_head(const std::vector<NoteHead>& heads, const HeadIndex& index,
                 const common::PointF& point, double deg,
                 const StaffSymbolOptions::Slides& options) {
    const double max_dx = options.head_gap_x_deg * deg;
    const double max_dy = options.head_gap_y_deg * deg;
    int best = -1;
    double best_distance = 1e18;
    for (const int head_index : index.near_x(point.x, index.max_half_width() + max_dx)) {
        const NoteHead& head = heads[static_cast<std::size_t>(head_index)];
        const auto [dx, dy] = head_point_gap(head, point);
        if (dx > max_dx || dy > max_dy) {
            continue;
        }
        const double distance = dx * dx + dy * dy;
        if (distance < best_distance - 1e-9 ||
            (std::abs(distance - best_distance) <= 1e-9 && (best < 0 || head_index < best))) {
            best_distance = distance;
            best = head_index;
        }
    }
    return best;
}

bool overlaps_head(const common::Rect& box, const std::vector<NoteHead>& heads,
                   const HeadIndex& index, int area, const StaffSymbolOptions::Slides& options) {
    const double middle_x = 0.5 * (static_cast<double>(box.x) + box.x1());
    for (const int head_index : index.near_x(middle_x, 0.5 * box.width + index.max_half_width())) {
        const NoteHead& head = heads[static_cast<std::size_t>(head_index)];
        const int x0 = std::max(box.x, head.box.x);
        const int x1 = std::min(box.x1(), head.box.x1());
        const int y0 = std::max(box.y, head.box.y);
        const int y1 = std::min(box.y1(), head.box.y1());
        const int overlap = std::max(0, x1 - x0) * std::max(0, y1 - y0);
        if (static_cast<double>(overlap) / std::max(1, area) > options.head_overlap_max) {
            return true;
        }
    }
    return false;
}

common::PointF extend_endpoint(const cv::Mat& ink, const common::PointF& start,
                               const common::PointF& direction, int sign, double deg) {
    const double norm = std::hypot(direction.x, direction.y);
    if (!(norm > 1e-6)) {
        return start;
    }
    const common::PointF unit{direction.x / static_cast<float>(norm),
                              direction.y / static_cast<float>(norm)};
    const int max_steps = std::max(2, static_cast<int>(std::lround(kSingleExtendDeg * deg)));
    const int max_gap = std::max(2, static_cast<int>(std::lround(0.8 * deg)));
    const int radius = std::max(1, static_cast<int>(std::lround(0.15 * deg)));
    common::PointF last = start;
    int gap = 0;
    for (int step = 1; step <= max_steps; ++step) {
        const int x = static_cast<int>(std::lround(start.x + sign * step * unit.x));
        const int y = static_cast<int>(std::lround(start.y + sign * step * unit.y));
        if (x < 0 || y < 0 || x >= ink.cols || y >= ink.rows) {
            break;
        }
        bool found = false;
        for (int offset = -radius; offset <= radius && !found; ++offset) {
            const int px = x + static_cast<int>(std::lround(-unit.y * offset));
            const int py = y + static_cast<int>(std::lround(unit.x * offset));
            if (px >= 0 && py >= 0 && px < ink.cols && py < ink.rows &&
                ink.at<unsigned char>(py, px) != 0) {
                found = true;
            }
        }
        if (found) {
            last = common::PointF{static_cast<float>(x), static_cast<float>(y)};
            gap = 0;
        } else if (++gap > max_gap) {
            break;
        }
    }
    return last;
}

} // namespace

void detect_staff_slides(const cv::Mat& ink, const cv::Mat& clean, double deg,
                         const std::vector<NoteHead>& heads,
                         const StaffSymbolOptions::Slides& options, std::vector<StaffSlide>& out,
                         const std::vector<Accidental>& accidentals) {
    out.clear();
    if (ink.empty() || clean.empty() || ink.type() != CV_8UC1 || clean.type() != CV_8UC1 ||
        ink.size() != clean.size() || !(deg > 0.0) || heads.empty()) {
        return;
    }
    cv::Mat line_mask = clean.clone();
    for (const NoteHead& head : heads) {
        blank_rect(line_mask, expanded(head.box, line_mask.cols, line_mask.rows));
    }
    for (const Accidental& accidental : accidentals) {
        blank_rect(line_mask, expanded(accidental.box, line_mask.cols, line_mask.rows));
    }
    std::vector<SlideLineSegment> segments = fit_slide_lines(line_mask, deg, options);
    merge_collinear_slide_lines(segments, deg, options);
    std::sort(segments.begin(), segments.end(),
              [](const SlideLineSegment& left, const SlideLineSegment& right) {
                  if (left.points.front().x != right.points.front().x) {
                      return left.points.front().x < right.points.front().x;
                  }
                  if (left.points.back().x != right.points.back().x) {
                      return left.points.back().x < right.points.back().x;
                  }
                  return left.box.y < right.box.y;
              });
    const HeadIndex index(heads);
    const double face_gap = kPairFaceGapDeg * deg;
    const double pair_min_length = options.pair_min_length_deg * deg;
    const double min_head_dx =
        std::max(options.merge_gap_deg * deg, std::max(4.0, options.min_length_deg * deg));
    struct PairProposal {
        StaffSlide slide;
        double cost{0.0};
        double residual{0.0};
    };
    std::map<std::pair<int, int>, PairProposal> pair_best;
    std::vector<StaffSlide> singles;
    for (const SlideLineSegment& segment : segments) {
        const common::PointF front = segment.points.front();
        const common::PointF back = segment.points.back();
        const bool short_pair =
            std::hypot(static_cast<double>(segment.box.width),
                       static_cast<double>(segment.box.height)) < pair_min_length &&
            accidental_gap(segment.box, accidentals) > kAccidentalGapDeg * deg;
        const std::vector<EndpointHead> left_heads =
            endpoint_heads(heads, index, front, deg, options);
        const std::vector<EndpointHead> right_heads =
            endpoint_heads(heads, index, back, deg, options);
        bool found_pair = false;
        double best_cost = 0.0;
        int best_from = -1;
        int best_to = -1;
        if (!short_pair) {
            for (const EndpointHead& left : left_heads) {
                for (const EndpointHead& right : right_heads) {
                    if (left.index == right.index) {
                        continue;
                    }
                    const NoteHead& left_head = heads[static_cast<std::size_t>(left.index)];
                    const NoteHead& right_head = heads[static_cast<std::size_t>(right.index)];
                    if (left_head.cx >= right_head.cx ||
                        static_cast<double>(right_head.cx) - left_head.cx < min_head_dx) {
                        continue;
                    }
                    if (front.x > left_head.box.x1() + face_gap ||
                        back.x < right_head.box.x - face_gap) {
                        continue;
                    }
                    const double cost = left.cost + right.cost;
                    if (!found_pair || cost < best_cost ||
                        (cost == best_cost && std::pair<int, int>{left.index, right.index} <
                                                  std::pair<int, int>{best_from, best_to})) {
                        found_pair = true;
                        best_cost = cost;
                        best_from = left.index;
                        best_to = right.index;
                    }
                }
            }
        }
        if (found_pair) {
            const NoteHead& left_head = heads[static_cast<std::size_t>(best_from)];
            const NoteHead& right_head = heads[static_cast<std::size_t>(best_to)];
            const double cost = box_distance(left_head, front) + box_distance(right_head, back);
            PairProposal proposal;
            proposal.slide.from_head = best_from;
            proposal.slide.to_head = best_to;
            proposal.slide.box = segment.box;
            proposal.slide.points = segment.points;
            proposal.cost = cost;
            proposal.residual = segment.residual;
            const std::pair<int, int> key{best_from, best_to};
            auto it = pair_best.find(key);
            if (it == pair_best.end() || proposal.residual < it->second.residual ||
                (proposal.residual == it->second.residual && proposal.cost < it->second.cost)) {
                pair_best[key] = std::move(proposal);
            }
            continue;
        }
        const int pre_from = nearest_head(heads, index, front, deg, options);
        const int pre_to = nearest_head(heads, index, back, deg, options);
        if (pre_from < 0 && pre_to < 0) {
            continue;
        }
        if (pre_from >= 0 && pre_to >= 0 && pre_from != pre_to) {
            continue;
        }
        StaffSlide slide;
        slide.points = {front, back};
        const common::PointF direction{back.x - front.x, back.y - front.y};
        slide.points.front() = extend_endpoint(ink, front, direction, -1, deg);
        slide.points.back() = extend_endpoint(ink, back, direction, 1, deg);
        slide.box = common::Rect{
            static_cast<int>(std::floor(slide.points.front().x)),
            static_cast<int>(std::floor(std::min(slide.points.front().y, slide.points.back().y))),
            std::max(1,
                     static_cast<int>(std::ceil(slide.points.back().x - slide.points.front().x))),
            std::max(1, static_cast<int>(
                            std::ceil(std::abs(slide.points.back().y - slide.points.front().y))))};
        if (overlaps_head(slide.box, heads, index, slide.box.width * slide.box.height, options)) {
            continue;
        }
        slide.from_head = nearest_head(heads, index, slide.points.front(), deg, options);
        slide.to_head = nearest_head(heads, index, slide.points.back(), deg, options);
        if (slide.from_head < 0 && slide.to_head < 0) {
            continue;
        }
        if (slide.from_head >= 0 && slide.to_head >= 0 && slide.from_head != slide.to_head) {
            continue;
        }
        singles.push_back(std::move(slide));
    }
    out = std::move(singles);
    std::vector<PairProposal> proposals;
    proposals.reserve(pair_best.size());
    for (auto& entry : pair_best) {
        proposals.push_back(std::move(entry.second));
    }
    std::sort(proposals.begin(), proposals.end(),
              [](const PairProposal& left, const PairProposal& right) {
                  if (left.cost != right.cost) {
                      return left.cost < right.cost;
                  }
                  if (left.slide.box.x != right.slide.box.x) {
                      return left.slide.box.x < right.slide.box.x;
                  }
                  if (left.slide.from_head != right.slide.from_head) {
                      return left.slide.from_head < right.slide.from_head;
                  }
                  return left.slide.to_head < right.slide.to_head;
              });
    for (PairProposal& proposal : proposals) {
        bool duplicate = false;
        for (const StaffSlide& kept : out) {
            if (rect_overlap_ratio(proposal.slide.box, kept.box) >= kPairDuplicateOverlapRatio) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            out.push_back(std::move(proposal.slide));
        }
    }
    std::sort(out.begin(), out.end(), [](const StaffSlide& a, const StaffSlide& b) {
        if (a.box.x != b.box.x) {
            return a.box.x < b.box.x;
        }
        if (a.from_head != b.from_head) {
            return a.from_head < b.from_head;
        }
        return a.to_head < b.to_head;
    });
}

} // namespace aiaomr::measure::detail::staff
