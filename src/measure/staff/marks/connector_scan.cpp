#include "connector_scan.hpp"
#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

// 连音弧检测：tie/slur 是细弧（厚度约 1–3px @deg=17），被谱线/符干/横梁/符尾包围。
// 候选优先，不再按符头对切 ROI：
//   1) 输入 arc_ink 已经去掉谱线、符干/梁/尾框与 pair 滑线/临时记号；本函数再把符头框抹掉，
//      让贴符头的弧变成独立连通块；
//   2) 整格只做一次 8 连通域，每个连通块只 profile 一次：宽度/高度/厚度/fill/bow/逐列平滑性；
//   3) 弧的左/右端点分别用 x 索引找附近符头（y 距、x 距中心或框边与原判据一致）；
//      在小候选集合里选端点代价最小的 (from,to)，并列判歧义丢弃；
//   4) 按 cx 是否还有别的符头分 tie / slur；触整格左右边界视为跨格弧，留给跨小节补检。
// 参数单位 deg=五线间距；判据阈值见 StaffSymbolOptions::Connectors。
namespace aiaomr::measure::detail::staff {
namespace {

constexpr double kMaxCenterDyDeg = 0.3; // 同音高：|cy 差| 上限
constexpr double kMinChordDxDeg = 0.2;  // 同和弦：cx 差 <= 该值不算一对
// 弧中心线的纵向覆盖范围 / 墨迹框高：连音弧的高度应分布在整条轨迹上；三连音括线
// （moujiki 实测 23 个假 tie）高度主要来自两端竖钩，中心线只在顶部少量起伏。实测
// 已接受 connector 为 0.56–0.97，括线为 0.34–0.44；0.5 为分界。
constexpr double kMinCenterlineHeightRatio = 0.5;
// 轨迹总纵向行程 / 纵向范围：平滑单拱弧的总行程接近范围（实测已接受 connector
// ≤3.0）；doukoukai 的颤音波浪线（23 段起伏）为 10.1；5.0 为分界。
constexpr double kMaxTrajectoryVariationRatio = 5.0;
// 一个弧候选可能同时贴到多个符头组合（和弦/邻近头）：端点总代价并列时按歧义处理。
// 0.01deg≈0.24px@deg24，只拦对称并列，不是固定 px 阈值。
constexpr double kEndpointCostTieRatio = 0.01;

struct Component {
    common::Rect box;
    double thickness{0.0};
    double fill{0.0};
    double bow{0.0};
    std::vector<common::PointF> points; // 逐列墨迹均值，x 升序
};

struct EndpointHead {
    int index{-1};
    double cost{0.0};
};

// 把 label 的像素统计工作成 Component；宽/高/厚度/填充率/bow/轨迹平滑性不合格返回 false。
bool profile_component(const cv::Mat& labels, const cv::Mat& stats, int label, double deg,
                       const StaffSymbolOptions::Connectors& options, Component& component) {
    const int x = stats.at<int>(label, cv::CC_STAT_LEFT);
    const int y = stats.at<int>(label, cv::CC_STAT_TOP);
    const int width = stats.at<int>(label, cv::CC_STAT_WIDTH);
    const int height = stats.at<int>(label, cv::CC_STAT_HEIGHT);
    const int area = stats.at<int>(label, cv::CC_STAT_AREA);
    if (width < options.min_span_deg * deg || height > options.max_height_deg * deg) {
        return false;
    }
    // tie/slur 是横扁弧；斜率接近 45° 的短连通块更像滑线/梁残片，不能靠放宽 ROI 收成 slur。
    if (height * 1.2 > width) {
        return false;
    }
    const double fill = static_cast<double>(area) / std::max(1, width * height);
    if (fill > options.fill_max) {
        return false;
    }
    std::vector<int> column_count(static_cast<std::size_t>(width), 0);
    std::vector<double> column_sum(static_cast<std::size_t>(width), 0.0);
    for (int row = 0; row < height; ++row) {
        const int* label_row = labels.ptr<int>(y + row);
        for (int column = 0; column < width; ++column) {
            if (label_row[x + column] != label) {
                continue;
            }
            column_count[static_cast<std::size_t>(column)] += 1;
            column_sum[static_cast<std::size_t>(column)] += static_cast<double>(y + row);
        }
    }
    std::vector<int> sorted_counts = column_count;
    std::sort(sorted_counts.begin(), sorted_counts.end());
    const double median_thickness = sorted_counts[static_cast<std::size_t>(width / 2)];
    if (median_thickness < options.min_thickness_deg * deg ||
        median_thickness > options.max_thickness_deg * deg) {
        return false;
    }
    std::vector<common::PointF> points;
    points.reserve(static_cast<std::size_t>(width));
    for (int column = 0; column < width; ++column) {
        const int count = column_count[static_cast<std::size_t>(column)];
        if (count == 0) {
            continue;
        }
        points.push_back(common::PointF{
            static_cast<float>(x + column),
            static_cast<float>(column_sum[static_cast<std::size_t>(column)] / count)});
    }
    if (points.size() < 2) {
        return false;
    }
    const common::PointF first = points.front();
    const common::PointF last = points.back();
    const double chord_dx = static_cast<double>(last.x) - first.x;
    double bow = 0.0;
    for (const common::PointF& point : points) {
        const double chord_y = chord_dx == 0.0
                                   ? static_cast<double>(first.y)
                                   : static_cast<double>(first.y) +
                                         (static_cast<double>(last.y) - first.y) *
                                             (static_cast<double>(point.x) - first.x) / chord_dx;
        bow = std::max(bow, std::abs(static_cast<double>(point.y) - chord_y));
    }
    if (bow < options.min_bow_deg * deg) {
        return false;
    }
    // 高度不能只由两端竖钩撑起：括线的 bow 会被钩子伪造，但中心线高度覆盖不了框高。
    double min_point_y = points.front().y;
    double max_point_y = points.front().y;
    for (const common::PointF& point : points) {
        min_point_y = std::min(min_point_y, static_cast<double>(point.y));
        max_point_y = std::max(max_point_y, static_cast<double>(point.y));
    }
    if (max_point_y - min_point_y < kMinCenterlineHeightRatio * height) {
        return false;
    }
    // 波浪线/颤音线：逐列均值上下多次往返，总纵向行程远大于纵向范围；单拱弧不会。
    double variation = 0.0;
    for (std::size_t index = 1; index < points.size(); ++index) {
        variation += std::abs(static_cast<double>(points[index].y) -
                              static_cast<double>(points[index - 1].y));
    }
    if (variation > kMaxTrajectoryVariationRatio * (max_point_y - min_point_y)) {
        return false;
    }
    // 轨迹平滑性：连音弧是平滑弧线，逐列墨迹均值不应有跳变。把符头/横梁残迹串起来的折线
    // （端点恰好落在符头中心、中间竖直跳 10px 级）bow 也够大，只有这条闸能拒掉。
    const double max_step = options.max_point_step_deg * deg;
    for (std::size_t index = 1; index < points.size(); ++index) {
        if (std::abs(static_cast<double>(points[index].y) -
                     static_cast<double>(points[index - 1].y)) > max_step) {
            return false;
        }
    }
    component.box = common::Rect{x, y, width, height};
    component.thickness = median_thickness;
    component.fill = fill;
    component.bow = bow;
    component.points = std::move(points);
    return true;
}

// 端点是否贴到某个符头：y 距符头中心、x 距中心或距符头框边缘（取更松的口径）。
bool endpoint_touches(const NoteHead& head, const common::PointF& point, double deg,
                      const StaffSymbolOptions::Connectors& options) {
    if (std::abs(static_cast<double>(point.y) - head.cy) > options.head_y_tol_deg * deg) {
        return false;
    }
    if (std::abs(static_cast<double>(point.x) - head.cx) <= options.head_x_tol_deg * deg) {
        return true;
    }
    const double gap = std::max({static_cast<double>(head.box.x) - point.x,
                                 static_cast<double>(point.x) - head.box.x1(), 0.0});
    return gap <= options.edge_tol_deg * deg;
}

// 端点离符头框的距离（已在容差内）；越小越像这个符头的端点。
double endpoint_cost(const NoteHead& head, const common::PointF& point) {
    const auto [dx, dy] = head_point_gap(head, point);
    return std::hypot(dx, dy);
}

// 某端点附近所有满足“贴头”判据的符头；半径由贴头容差与最大头半宽推出。
std::vector<EndpointHead> endpoint_heads(double deg, const std::vector<NoteHead>& heads,
                                         const HeadIndex& index, const common::PointF& point,
                                         const StaffSymbolOptions::Connectors& options) {
    const double x_radius =
        std::max(options.head_x_tol_deg * deg, index.max_half_width() + options.edge_tol_deg * deg);
    std::vector<EndpointHead> out;
    for (const int head_index : index.near_x(point.x, x_radius)) {
        const NoteHead& head = heads[static_cast<std::size_t>(head_index)];
        if (!endpoint_touches(head, point, deg, options)) {
            continue;
        }
        out.push_back(EndpointHead{head_index, endpoint_cost(head, point)});
    }
    return out;
}

} // namespace

namespace {

// 同音高（tie 可连接）的符头对：同谱线/同间或中心 y 差在同音高容差内；-1 是谱表外/
// 另一轴哨兵，不参与同线/同间比较。
bool same_staff_position(const NoteHead& left, const NoteHead& right, double deg) {
    const bool same_line = left.line_index >= 0 && left.line_index == right.line_index;
    const bool same_space = left.space_index >= 0 && left.space_index == right.space_index;
    const bool same_y = deg > 0.0 && std::abs(left.cy - right.cy) <= kMaxCenterDyDeg * deg;
    return same_line || same_space || same_y;
}

} // namespace

const char* connector_kind(const NoteHead& left, const NoteHead& right, double deg, bool adjacent) {
    if (!adjacent) {
        return "slur";
    }
    return same_staff_position(left, right, deg) ? "tie" : "slur";
}

void detect_connectors(cv::Mat arc_ink, double deg, const std::vector<NoteHead>& heads,
                       const StaffSymbolOptions::Connectors& options,
                       std::vector<ConnectorMark>& out) {
    if (arc_ink.empty() || arc_ink.type() != CV_8UC1 || !(deg > 0.0) || heads.size() < 2) {
        return;
    }
    // arc_ink 是调用方移交的可丢弃工作副本：原地抹符头框，不再 clone 整帧。
    for (const NoteHead& head : heads) {
        blank_rect(arc_ink, expanded(head.box, arc_ink.cols, arc_ink.rows));
    }
    if (arc_ink.cols <= 2 || arc_ink.rows <= 2) {
        return;
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count =
        cv::connectedComponentsWithStats(arc_ink, labels, stats, centroids, 8, CV_32S);
    if (count <= 1) {
        return;
    }
    const HeadIndex index(heads);
    const double min_chord = kMinChordDxDeg * deg;
    const double min_span = options.min_span_deg * deg;
    const double max_span = options.max_span_deg * deg;
    const double tie_tolerance = kEndpointCostTieRatio * deg;
    for (int label = 1; label < count; ++label) {
        Component component;
        if (!profile_component(labels, stats, label, deg, options, component)) {
            continue;
        }
        // 触左右裁片边缘才是可能被裁断的跨格弧；上下边缘只是留白。
        if (component.box.x <= 0 || component.box.x1() >= arc_ink.cols) {
            continue;
        }
        const std::vector<EndpointHead> left_heads =
            endpoint_heads(deg, heads, index, component.points.front(), options);
        const std::vector<EndpointHead> right_heads =
            endpoint_heads(deg, heads, index, component.points.back(), options);
        if (left_heads.empty() || right_heads.empty()) {
            continue;
        }
        // 端点可同时贴到和弦里上下多个符头（叠置三音/四音和弦）：罗列所有合法符头对，取
        // 总代价在容差内最小的一组。若等代价读法里有且仅有一个“同音高且相邻”的 tie 对，
        // 优先它（中间符头会同时几乎等距贴住弧端，弧仍属同音高的那条 tie）；否则仍按
        // 多解歧义弃权，不猜声部/slur。
        struct CandidatePair {
            int from{-1};
            int to{-1};
            double cost{0.0};
            bool tie{false};
        };
        std::vector<CandidatePair> pairs;
        double best_cost = 0.0;
        for (const EndpointHead& left : left_heads) {
            for (const EndpointHead& right : right_heads) {
                if (left.index == right.index) {
                    continue;
                }
                const NoteHead& left_head = heads[static_cast<std::size_t>(left.index)];
                const NoteHead& right_head = heads[static_cast<std::size_t>(right.index)];
                const double dx = static_cast<double>(right_head.cx) - left_head.cx;
                if (dx <= min_chord || dx < min_span || dx > max_span) {
                    continue;
                }
                const bool adjacent = !index.has_between(left_head.cx, right_head.cx, min_chord);
                const double cost = left.cost + right.cost;
                if (pairs.empty() || cost < best_cost) {
                    best_cost = cost;
                }
                pairs.push_back(
                    CandidatePair{left.index, right.index, cost,
                                  adjacent && same_staff_position(left_head, right_head, deg)});
            }
        }
        if (pairs.empty()) {
            continue;
        }
        std::vector<const CandidatePair*> tied;
        std::vector<const CandidatePair*> tie_readings;
        for (const CandidatePair& pair : pairs) {
            if (pair.cost > best_cost + tie_tolerance) {
                continue;
            }
            tied.push_back(&pair);
            if (pair.tie) {
                tie_readings.push_back(&pair);
            }
        }
        const CandidatePair* chosen = nullptr;
        if (tie_readings.size() == 1) {
            // 唯一 tie 优先只在「窗口里没有严格更便宜的非 tie 读法」时生效：注释写的是
            // 「等代价读法里优先 tie」，实现若只看「窗口里有且仅有一个 tie」，就会放弃更近的
            // 端点组合，把弧绑到音高相同的另一组符头上。更便宜的非 tie 存在时按多解弃权，不猜。
            const CandidatePair* tie = tie_readings.front();
            bool cheaper_non_tie = false;
            for (const CandidatePair* candidate : tied) {
                if (!candidate->tie && candidate->cost < tie->cost) {
                    cheaper_non_tie = true;
                    break;
                }
            }
            if (!cheaper_non_tie) {
                chosen = tie;
            }
        } else if (tie_readings.empty() && tied.size() == 1) {
            chosen = tied.front();
        }
        if (chosen == nullptr) {
            continue;
        }
        const NoteHead& left = heads[static_cast<std::size_t>(chosen->from)];
        const NoteHead& right = heads[static_cast<std::size_t>(chosen->to)];
        const bool adjacent = !index.has_between(left.cx, right.cx, min_chord);
        ConnectorMark mark;
        mark.kind = connector_kind(left, right, deg, adjacent);
        mark.from_head = chosen->from;
        mark.to_head = chosen->to;
        mark.box = component.box;
        mark.points = std::move(component.points);
        out.push_back(std::move(mark));
    }
    std::sort(out.begin(), out.end(), [](const ConnectorMark& left, const ConnectorMark& right) {
        if (left.from_head != right.from_head) {
            return left.from_head < right.from_head;
        }
        return left.to_head < right.to_head;
    });
}

} // namespace aiaomr::measure::detail::staff
