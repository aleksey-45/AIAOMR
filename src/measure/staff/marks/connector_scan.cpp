#include "connector_scan.hpp"
#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <map>
#include <numeric>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

// 连音弧检测：tie/slur 是细弧（厚度约 1–3px @deg=17），被谱线/符干/横梁/符尾包围。
// 步骤与判据（参数见 StaffSymbolOptions::Connectors，单位 deg=五线间距）：
//   1) clean ink = 二值墨 - 纯谱线像素 - stems/beams/flags 框（外扩 1px）；
//   2) 按 cx 排序符头两两配对：跨度 0.8–6deg、非同和弦（dx>0.2deg）；
//   3) 在两头之间 ROI（y 覆盖两头 cy ±2.5deg）找连通块，几何闸：
//      宽 >= min_span、高 <= max_height、逐列墨迹数中位（=弧厚度）在 [min_thickness,
//      max_thickness]、fill=area/(w*h) <= fill_max、弧顶偏离两端连线 >= min_bow（排直线/谱线）；
//   4) 端点关联：弧折线首/末点的 y 距对应符头 cy <= head_y_tol，x 距符头中心 <= head_x_tol
//      或距符头框边缘 <= edge_tol；触裁片边缘（可能被切断的跨小节弧）整块丢弃；
//   5) 同一连通墨迹可能被多个符头对裁剪命中：按全局连通域 ink id 归组，每组只留端点
//      匹配最好的一条（歧义不输出），消除 1 弧多 connector 的重复；
//   6) 相邻且同音高 tie / 其余（含端点同音高但中间还有符头的多音弧）slur。
// 说明：连通块可能把符头墨迹连进来（弧端常贴符头），所以厚度用“逐列墨迹数的中位”而不是
// area/width，符头只占少数列，不会把弧判成粗块。
namespace aiaomr::measure::detail::staff {
namespace {

constexpr double kMaxCenterDyDeg = 0.3; // 同音高：|cy 差| 上限
constexpr double kMinChordDxDeg = 0.2;  // 同和弦：cx 差 <= 该值不算一对
constexpr double kRoiPadYDeg = 5.0;     // ROI 纵向余量（含低音弧底）
// 同一弧墨迹归组时端点代价“并列”的容差：0.01deg≈0.24px@deg24，并列且面积相同才判歧义。
constexpr double kEndpointCostTieRatio = 0.01;

// 一个候选连通块（裁片坐标）。
struct Component {
    common::Rect box;
    int area{0};
    double median_thickness{0.0};
    double fill{0.0};
    double bow{0.0};
    std::vector<common::PointF> points; // 逐列墨迹均值，x 升序
};

// 把 label 的像素统计工作成 Component；宽/高/厚度/填充率/bow 不合格返回 false。
bool profile_component(const cv::Mat& labels, const cv::Mat& stats, int label, int roi_x, int roi_y,
                       const cv::Mat& global_labels, double deg,
                       const StaffSymbolOptions::Connectors& options, Component& component,
                       int& ink_id) {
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
    std::map<int, int> ink_counts;
    for (int row = 0; row < height; ++row) {
        const int* label_row = labels.ptr<int>(y + row);
        const int* global_row = global_labels.ptr<int>(roi_y + y + row);
        for (int column = 0; column < width; ++column) {
            if (label_row[x + column] != label) {
                continue;
            }
            column_count[static_cast<std::size_t>(column)] += 1;
            column_sum[static_cast<std::size_t>(column)] += static_cast<double>(y + row);
            ink_counts[global_row[roi_x + x + column]] += 1;
        }
    }
    ink_id = -1;
    int ink_best = 0;
    for (const auto& entry : ink_counts) {
        if (entry.first > 0 && entry.second > ink_best) {
            ink_best = entry.second;
            ink_id = entry.first;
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
            static_cast<float>(roi_x + x + column),
            static_cast<float>(roi_y) +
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
    // 轨迹平滑性：连音弧是平滑弧线，逐列墨迹均值不应有跳变。把符头/横梁残迹串起来的折线
    // （端点恰好落在符头中心、中间竖直跳 10px 级）bow 也够大，只有这条闸能拒掉。
    const double max_step = options.max_point_step_deg * deg;
    for (std::size_t index = 1; index < points.size(); ++index) {
        if (std::abs(static_cast<double>(points[index].y) -
                     static_cast<double>(points[index - 1].y)) > max_step) {
            return false;
        }
    }
    component.box = common::Rect{roi_x + x, roi_y + y, width, height};
    component.area = area;
    component.median_thickness = median_thickness;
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
    const double dx = std::max({static_cast<double>(head.box.x) - point.x,
                                static_cast<double>(point.x) - head.box.x1(), 0.0});
    const double dy = std::max({static_cast<double>(head.box.y) - point.y,
                                static_cast<double>(point.y) - head.box.y1(), 0.0});
    return std::hypot(dx, dy);
}

// 符干框抹除会把横跨符干的弧/长连音线切断（v4 整小节 slur 0→7 被高音符干切成 0→6 与
// 6→7 两段）：在抹除后的符干框两侧，若同一行在该半径内都有墨，就把中间补回。只补
// “两侧都有墨”的行，不凭空造线；横梁/符头已另行抹除/保留，不受影响。
// 半径按 deg 取 0.15deg（deg≈23.5 时≈3.5px），不是固定 px 门限。
constexpr double kStemBridgeDeg = 0.15;
void bridge_stem_gaps(cv::Mat& clean, const std::vector<Stem>& stems, double deg) {
    const int bridge_px = std::max(1, static_cast<int>(std::lround(kStemBridgeDeg * deg)));
    for (const Stem& stem : stems) {
        const common::Rect box = expanded(stem.box, clean.cols, clean.rows);
        for (int y = box.y; y < box.y1(); ++y) {
            int left = -1;
            for (int x = box.x - 1, step = 0; x >= 0 && step <= bridge_px; --x, ++step) {
                if (clean.at<unsigned char>(y, x) != 0) {
                    left = x;
                    break;
                }
            }
            int right = -1;
            for (int x = box.x1(), step = 0; x < clean.cols && step <= bridge_px; ++x, ++step) {
                if (clean.at<unsigned char>(y, x) != 0) {
                    right = x;
                    break;
                }
            }
            if (left >= 0 && right >= 0) {
                for (int x = left; x <= right; ++x) {
                    clean.at<unsigned char>(y, x) = 1;
                }
            }
        }
    }
}

} // namespace

const char* connector_kind(const NoteHead& left, const NoteHead& right, double deg, bool adjacent) {
    if (!adjacent) {
        return "slur";
    }
    // 合法 on-staff 索引为 line 0..4、space 0..3；<0 是谱表外延伸/另一轴哨兵，不能相等即同线同间。
    const bool same_line = left.line_index >= 0 && left.line_index == right.line_index;
    const bool same_space = left.space_index >= 0 && left.space_index == right.space_index;
    const bool same_y = deg > 0.0 && std::abs(left.cy - right.cy) <= kMaxCenterDyDeg * deg;
    return (same_line || same_space || same_y) ? "tie" : "slur";
}

void detect_connectors(const std::vector<uint8_t>& ink, int width, int height, double deg,
                       const std::vector<float>& staff_lines, const std::vector<NoteHead>& heads,
                       const std::vector<Stem>& stems, const std::vector<BeamMark>& beams,
                       const std::vector<FlagMark>& flags,
                       const StaffSymbolOptions::Connectors& options,
                       std::vector<ConnectorMark>& out) {
    if (width <= 2 || height <= 2 || !(deg > 0.0) || heads.size() < 2 ||
        ink.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return;
    }
    cv::Mat binary(height, width, CV_8UC1);
    std::memcpy(binary.data, ink.data(), ink.size());
    // clean：去纯谱线像素（符干/符头穿过线时竖 run 更厚，不会被误删）；再抹 stem/beam/flag 框。
    cv::Mat clean = glyph_ink_without_staff_lines(binary, staff_lines);
    for (const Stem& stem : stems) {
        blank_rect(clean, expanded(stem.box, width, height));
    }
    for (const BeamMark& beam : beams) {
        blank_rect(clean, beam_box(beam, width, height));
    }
    for (const FlagMark& flag : flags) {
        blank_rect(clean, expanded(flag.box, width, height));
    }
    bridge_stem_gaps(clean, stems, deg);

    // 全局连通域 id：同一弧墨迹在不同符头对 ROI 里会被裁成不同片段，归组后只留一条。
    cv::Mat global_labels;
    cv::Mat global_stats;
    cv::Mat global_centroids;
    cv::connectedComponentsWithStats(clean, global_labels, global_stats, global_centroids, 8,
                                     CV_32S);

    std::vector<int> order(heads.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&heads](int left, int right) {
        if (heads[left].cx != heads[right].cx) {
            return heads[left].cx < heads[right].cx;
        }
        if (heads[left].cy != heads[right].cy) {
            return heads[left].cy < heads[right].cy;
        }
        return left < right;
    });

    const double min_span = options.min_span_deg * deg;
    const double max_span = options.max_span_deg * deg;
    const double min_chord = kMinChordDxDeg * deg;
    const double roi_pad = kRoiPadYDeg * deg;
    struct Candidate {
        ConnectorMark mark;
        int ink_id{-1};
        double endpoint_cost{0.0};
        int area{0};
        bool complete{false};
    };
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < order.size(); ++i) {
        for (std::size_t j = i + 1; j < order.size(); ++j) {
            const NoteHead& left = heads[static_cast<std::size_t>(order[i])];
            const NoteHead& right = heads[static_cast<std::size_t>(order[j])];
            const double dx = static_cast<double>(right.cx) - left.cx;
            if (dx <= min_chord || dx < min_span || dx > max_span) {
                continue;
            }
            const int roi_x = std::clamp(static_cast<int>(std::floor(left.cx)), 0, width - 1);
            const int roi_x1 =
                std::clamp(static_cast<int>(std::ceil(right.cx)) + 1, roi_x + 1, width);
            const double min_cy = std::min(left.cy, right.cy);
            const double max_cy = std::max(left.cy, right.cy);
            const int roi_y =
                std::clamp(static_cast<int>(std::floor(min_cy - roi_pad)), 0, height - 1);
            const int roi_y1 =
                std::clamp(static_cast<int>(std::ceil(max_cy + roi_pad)) + 1, roi_y + 1, height);
            const cv::Mat roi =
                clean(cv::Rect(roi_x, roi_y, roi_x1 - roi_x, roi_y1 - roi_y)).clone();
            cv::Mat labels;
            cv::Mat stats;
            cv::Mat centroids;
            const int count =
                cv::connectedComponentsWithStats(roi, labels, stats, centroids, 8, CV_32S);
            bool found = false;
            Component best;
            int best_ink_id = -1;
            for (int label = 1; label < count; ++label) {
                Component component;
                int ink_id = -1;
                if (!profile_component(labels, stats, label, roi_x, roi_y, global_labels, deg,
                                       options, component, ink_id)) {
                    continue;
                }
                // 触左右裁片边缘才是可能被跨小节切断的弧；上下边缘只是五线/裁片留白，
                // 弧底贴下缘（M67 的 sl.）不能因此整条丢弃。
                if (component.box.x <= 0 || component.box.x1() >= width) {
                    continue;
                }
                if (!endpoint_touches(left, component.points.front(), deg, options) ||
                    !endpoint_touches(right, component.points.back(), deg, options)) {
                    continue;
                }
                if (!found || component.box.area() < best.box.area()) {
                    best = std::move(component);
                    best_ink_id = ink_id;
                    found = true;
                }
            }
            if (!found) {
                continue;
            }
            // 两端之间是否还有别的符头（严格在 cx 之间）：决定 tie 只看相邻同音高。
            bool adjacent = true;
            for (std::size_t k = 0; k < heads.size(); ++k) {
                if (static_cast<int>(k) == order[i] || static_cast<int>(k) == order[j]) {
                    continue;
                }
                if (heads[k].cx > left.cx + min_chord && heads[k].cx < right.cx - min_chord) {
                    adjacent = false;
                    break;
                }
            }
            Candidate candidate;
            ConnectorMark& mark = candidate.mark;
            mark.kind = connector_kind(left, right, deg, adjacent);
            mark.from_head = order[i];
            mark.to_head = order[j];
            mark.box = best.box;
            mark.points = std::move(best.points);
            candidate.ink_id = best_ink_id;
            candidate.endpoint_cost =
                endpoint_cost(left, mark.points.front()) + endpoint_cost(right, mark.points.back());
            candidate.area = best.box.area();
            if (best_ink_id > 0) {
                candidate.complete =
                    global_stats.at<int>(best_ink_id, cv::CC_STAT_LEFT) == best.box.x &&
                    global_stats.at<int>(best_ink_id, cv::CC_STAT_TOP) == best.box.y &&
                    global_stats.at<int>(best_ink_id, cv::CC_STAT_WIDTH) == best.box.width &&
                    global_stats.at<int>(best_ink_id, cv::CC_STAT_HEIGHT) == best.box.height;
            }
            candidates.push_back(std::move(candidate));
        }
    }
    // 同一连通墨迹只留一条：先选未被 ROI 裁断的完整墨迹（否则长弧会被裁成多个端点恰在
    // 符头中心的片段，按端点代价反而不如完整弧），再比端点代价、面积；并列视为歧义。
    std::map<int, std::vector<Candidate>> groups;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const int key =
            candidates[index].ink_id > 0 ? candidates[index].ink_id : -1 - static_cast<int>(index);
        groups[key].push_back(std::move(candidates[index]));
    }
    for (auto& entry : groups) {
        std::vector<Candidate>& group = entry.second;
        std::sort(group.begin(), group.end(), [](const Candidate& a, const Candidate& b) {
            if (a.complete != b.complete) {
                return a.complete;
            }
            if (a.endpoint_cost != b.endpoint_cost) {
                return a.endpoint_cost < b.endpoint_cost;
            }
            if (a.area != b.area) {
                return a.area > b.area;
            }
            if (a.mark.from_head != b.mark.from_head) {
                return a.mark.from_head < b.mark.from_head;
            }
            return a.mark.to_head < b.mark.to_head;
        });
        const Candidate& best = group.front();
        bool ambiguous = false;
        const double tie_tolerance = kEndpointCostTieRatio * deg;
        for (std::size_t index = 1; index < group.size(); ++index) {
            if (group[index].complete == best.complete &&
                std::abs(group[index].endpoint_cost - best.endpoint_cost) <= tie_tolerance &&
                group[index].area == best.area &&
                (group[index].mark.from_head != best.mark.from_head ||
                 group[index].mark.to_head != best.mark.to_head)) {
                ambiguous = true;
                break;
            }
        }
        if (ambiguous) {
            continue;
        }
        out.push_back(best.mark);
    }
    std::sort(out.begin(), out.end(), [](const ConnectorMark& left, const ConnectorMark& right) {
        if (left.from_head != right.from_head) {
            return left.from_head < right.from_head;
        }
        return left.to_head < right.to_head;
    });
}

} // namespace aiaomr::measure::detail::staff
