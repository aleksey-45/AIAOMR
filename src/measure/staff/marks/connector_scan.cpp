#include "connector_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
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
//   5) 同音高 tie / 不同音高 slur（connector_kind）。
// 说明：连通块可能把符头墨迹连进来（弧端常贴符头），所以厚度用“逐列墨迹数的中位”而不是
// area/width，符头只占少数列，不会把弧判成粗块。
namespace aiaomr::measure::detail::staff {
namespace {

constexpr int kExpandPx = 1;
constexpr double kMaxCenterDyDeg = 0.3; // 同音高：|cy 差| 上限
constexpr double kMinChordDxDeg = 0.2;  // 同和弦：cx 差 <= 该值不算一对
constexpr double kRoiPadYDeg = 5.0;     // ROI 纵向余量（含低音弧底）

common::Rect clamp_rect(int x0, int y0, int x1, int y1, int width, int height) {
    x0 = std::clamp(x0, 0, width);
    y0 = std::clamp(y0, 0, height);
    x1 = std::clamp(x1, 0, width);
    y1 = std::clamp(y1, 0, height);
    return common::Rect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

void blank_rect(cv::Mat& ink, const common::Rect& rect) {
    if (rect.empty()) {
        return;
    }
    ink(cv::Rect(rect.x, rect.y, rect.width, rect.height)).setTo(0);
}

common::Rect expanded(const common::Rect& rect, int width, int height) {
    return clamp_rect(rect.x - kExpandPx, rect.y - kExpandPx, rect.x1() + kExpandPx,
                      rect.y1() + kExpandPx, width, height);
}

common::Rect beam_box(const BeamMark& beam, int width, int height) {
    int left = static_cast<int>(std::floor(beam.quad[0].x));
    int right = static_cast<int>(std::ceil(beam.quad[0].x));
    int top = static_cast<int>(std::floor(beam.quad[0].y));
    int bottom = static_cast<int>(std::ceil(beam.quad[0].y));
    for (const common::PointF& point : beam.quad) {
        left = std::min(left, static_cast<int>(std::floor(point.x)));
        right = std::max(right, static_cast<int>(std::ceil(point.x)));
        top = std::min(top, static_cast<int>(std::floor(point.y)));
        bottom = std::max(bottom, static_cast<int>(std::ceil(point.y)));
    }
    // 与 clamp_rect 一样用右/下开区间，再外扩 1px。
    return clamp_rect(left - kExpandPx, top - kExpandPx, right + kExpandPx + 1,
                      bottom + kExpandPx + 1, width, height);
}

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
                       double deg, const StaffSymbolOptions::Connectors& options,
                       Component& component) {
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

} // namespace

const char* connector_kind(const NoteHead& left, const NoteHead& right, double deg) {
    const bool same_line = left.line_index >= 2 && left.line_index == right.line_index;
    const bool same_space = left.space_index >= 2 && left.space_index == right.space_index;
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
            for (int label = 1; label < count; ++label) {
                Component component;
                if (!profile_component(labels, stats, label, roi_x, roi_y, deg, options,
                                       component)) {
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
                    found = true;
                }
            }
            if (!found) {
                continue;
            }
            ConnectorMark mark;
            mark.kind = connector_kind(left, right, deg);
            mark.from_head = order[i];
            mark.to_head = order[j];
            mark.box = best.box;
            mark.points = std::move(best.points);
            out.push_back(std::move(mark));
        }
    }
    std::sort(out.begin(), out.end(), [](const ConnectorMark& left, const ConnectorMark& right) {
        if (left.from_head != right.from_head) {
            return left.from_head < right.from_head;
        }
        return left.to_head < right.to_head;
    });
}

} // namespace aiaomr::measure::detail::staff
