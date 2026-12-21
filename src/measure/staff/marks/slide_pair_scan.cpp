#include "slide_pair_scan.hpp"
#include "geometry.hpp"
#include "slide_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

// 符头对引导的滑线候选：在两个符头的 ROI 内找细直线连通域。
// 滑线常贴住符头（连成整块），不做去头处理会被形态闸整体拒掉（V/tenshi 的 16 分 sl.）；
// 临时记号（♯/♮/♭）压在滑线上时会打断笔画，pair_clean 已抹掉其框。
namespace aiaomr::measure::detail::staff {
namespace {

// 符头对 ROI 的纵向余量：v4/tenshi 滑线端点可越过符头中心约 1.4deg；2.5deg 覆盖且不把
// 谱表下方的大弧整段收进来。
constexpr double kPairRoiPadYDeg = 2.5;
// 符头对 ROI 的横向余量：V/tenshi 的 sl. 框左缘比左符头 cx 还靠左约 0.7deg；1.5deg 让整条
// 滑线落在 ROI 内，才不会被“贴 ROI 边”的弧片段闸误杀。
constexpr double kPairRoiPadXDeg = 1.5;
// pair 滑线端点距两符头相对面的最大缺口：v4 实测 0–0.6deg、night ~0.7deg；1.33deg 的
// ♯ 截断残段也需通过（见 kAccidentalGapDeg），故取 2.0deg；只贴一侧的短碎片缺口 ≥2.7deg。
constexpr double kPairFaceGapDeg = 2.0;
// 距已检出临时记号框该距离以内（0.5deg）的短滑线残段是“被字形截断”，允许短于 pair 最小长度。
constexpr double kAccidentalGapDeg = 0.5;
// 同一段墨迹的 pair 候选框重合比下限（多符头容差重叠时只留一条）。
constexpr double kPairDuplicateOverlapRatio = 0.6;

// 端点是否贴住某个指定符头（按 Slides.head_gap_* 容差）。pair ROI 已锚定左右两端符头，
// 被临时记号截短的线段端点可能离同侧别的符头略近一点（v4 bar11 1→2 的残段），按锚点
// 判定才不会把该给右端符头的端点错配回左端。
bool endpoint_near_head(const NoteHead& head, const common::PointF& point, double deg,
                        const StaffSymbolOptions::Slides& options) {
    const double dx = std::max({static_cast<double>(head.box.x) - point.x,
                                static_cast<double>(point.x) - head.box.x1(), 0.0});
    const double dy = std::max({static_cast<double>(head.box.y) - point.y,
                                static_cast<double>(point.y) - head.box.y1(), 0.0});
    return dx <= options.head_gap_x_deg * deg && dy <= options.head_gap_y_deg * deg;
}

double box_distance(const NoteHead& head, const common::PointF& point) {
    const double dx = std::max({static_cast<double>(head.box.x) - point.x,
                                static_cast<double>(point.x) - head.box.x1(), 0.0});
    const double dy = std::max({static_cast<double>(head.box.y) - point.y,
                                static_cast<double>(point.y) - head.box.y1(), 0.0});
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

// 一个通过直线形态闸的滑线候选（裁片像素坐标，points 左→右）。
struct LineSegment {
    common::Rect box;
    std::vector<common::PointF> points;
    double residual{0.0};
};

double segment_angle(const LineSegment& segment) {
    const double dx = segment.points.back().x - segment.points.front().x;
    const double dy = segment.points.back().y - segment.points.front().y;
    return std::atan2(std::abs(dy), std::abs(dx)) * 180.0 / std::acos(-1.0);
}

double endpoint_distance(const common::PointF& a, const common::PointF& b) {
    return std::hypot(static_cast<double>(a.x) - b.x, static_cast<double>(a.y) - b.y);
}

// 共线残段合并：V 视频帧里滑线在谱线交叉处会被 `glyph_ink_without_staff_lines` 切断
// （tenshi cell98 的 sl. 被切成 3 段），沿同一直线、间隔 <= merge_gap_deg 的段拼回一条。
void merge_collinear_segments(std::vector<LineSegment>& segments, double deg,
                              const StaffSymbolOptions::Slides& options) {
    const double max_gap = std::max(4.0, options.merge_gap_deg * deg);
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t i = 0; i < segments.size() && !changed; ++i) {
            for (std::size_t j = 0; j < segments.size(); ++j) {
                if (i == j || std::abs(segment_angle(segments[i]) - segment_angle(segments[j])) >
                                  options.merge_angle_tol_deg) {
                    continue;
                }
                const double gap = std::min(
                    {endpoint_distance(segments[i].points.front(), segments[j].points.front()),
                     endpoint_distance(segments[i].points.front(), segments[j].points.back()),
                     endpoint_distance(segments[i].points.back(), segments[j].points.front()),
                     endpoint_distance(segments[i].points.back(), segments[j].points.back())});
                if (gap > max_gap) {
                    continue;
                }
                std::vector<common::PointF> ends = {
                    segments[i].points.front(), segments[i].points.back(),
                    segments[j].points.front(), segments[j].points.back()};
                std::sort(ends.begin(), ends.end(),
                          [](const common::PointF& a, const common::PointF& b) {
                              return a.x != b.x ? a.x < b.x : a.y < b.y;
                          });
                LineSegment merged;
                merged.points = {ends.front(), ends.back()};
                merged.box = common::Rect{
                    static_cast<int>(std::floor(ends.front().x)),
                    static_cast<int>(std::floor(std::min(ends.front().y, ends.back().y))),
                    std::max(1, static_cast<int>(std::ceil(ends.back().x - ends.front().x))),
                    std::max(
                        1, static_cast<int>(std::ceil(std::abs(ends.back().y - ends.front().y))))};
                merged.residual = std::max(segments[i].residual, segments[j].residual);
                segments[i] = std::move(merged);
                segments.erase(segments.begin() + static_cast<std::ptrdiff_t>(j));
                changed = true;
                break;
            }
        }
    }
}

// 从 `local`（已去谱线/stem/beam/flag/符头框/临时记号框的 ROI 二值图）里找细直线连通域。
std::vector<LineSegment> line_segments(const cv::Mat& local, int offset_x, int offset_y, double deg,
                                       const StaffSymbolOptions::Slides& options) {
    std::vector<LineSegment> out;
    if (local.empty()) {
        return out;
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int components =
        cv::connectedComponentsWithStats(local, labels, stats, centroids, 8, CV_32S);
    const double min_length = std::max(4.0, options.min_length_deg * deg);
    const double max_thickness = std::max(2.0, options.max_thickness_deg * deg);
    const double max_residual = std::max(1.0, options.max_residual_deg * deg);
    for (int label = 1; label < components; ++label) {
        const int x = stats.at<int>(label, cv::CC_STAT_LEFT);
        const int y = stats.at<int>(label, cv::CC_STAT_TOP);
        const int width = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int height = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(label, cv::CC_STAT_AREA);
        if (width < 3 || height < 3 || area < 6) {
            continue;
        }
        const double span = std::hypot(static_cast<double>(width), static_cast<double>(height));
        if (span < min_length) {
            continue;
        }
        const double fill = static_cast<double>(area) / std::max(1, width * height);
        if (fill < options.min_fill || fill > options.max_fill) {
            continue;
        }
        const double thickness = static_cast<double>(area) / std::max(1.0, span);
        if (thickness > max_thickness) {
            continue;
        }
        std::vector<cv::Point> points;
        points.reserve(static_cast<std::size_t>(area));
        for (int row = 0; row < height; ++row) {
            const int* label_row = labels.ptr<int>(y + row);
            for (int column = 0; column < width; ++column) {
                if (label_row[x + column] == label) {
                    points.emplace_back(offset_x + x + column, offset_y + y + row);
                }
            }
        }
        if (points.size() < 2) {
            continue;
        }
        cv::Vec4f fitted;
        cv::fitLine(points, fitted, cv::DIST_L2, 0, 0.01, 0.01);
        const double vx = fitted[0];
        const double vy = fitted[1];
        if (std::abs(vx) < 1e-6) {
            continue;
        }
        // 角度用拟合方向（比两个最远像素点稳健），与水平线夹角必须在 [min,max]。
        const double angle = std::atan2(std::abs(vy), std::abs(vx)) * 180.0 / std::acos(-1.0);
        if (angle < options.min_angle_deg || angle > options.max_angle_deg) {
            continue;
        }
        int first = 0;
        int last = 0;
        double min_projection = 1e18;
        double max_projection = -1e18;
        std::vector<double> distances;
        distances.reserve(points.size());
        for (std::size_t index = 0; index < points.size(); ++index) {
            const double dx = points[index].x - fitted[2];
            const double dy = points[index].y - fitted[3];
            const double projection = dx * vx + dy * vy;
            if (projection < min_projection) {
                min_projection = projection;
                first = static_cast<int>(index);
            }
            if (projection > max_projection) {
                max_projection = projection;
                last = static_cast<int>(index);
            }
            distances.push_back(std::abs(dx * vy - dy * vx));
        }
        // 直线性：取 90 分位垂距（抗笔画端部 1–2px 小毛刺/临时记号残边），阈值仍为
        // max_residual_deg。实测 v4（deg≈24）滑线/被 ♯ 打断的残段 p90≈1.8–2.1px
        // → < 2.88px；弧顶浅弧片段（90×22，看似 14° 直线）p90≈3.6px → 被拒。
        const std::size_t residual_index = static_cast<std::size_t>(
            static_cast<double>(distances.size() - 1) * kSlideResidualPercentileRatio);
        std::nth_element(distances.begin(),
                         distances.begin() + static_cast<std::ptrdiff_t>(residual_index),
                         distances.end());
        const double residual = distances[residual_index];
        if (residual > max_residual) {
            continue;
        }
        int x1 = points[first].x;
        int y1 = points[first].y;
        int x2 = points[last].x;
        int y2 = points[last].y;
        if (x1 > x2) {
            std::swap(x1, x2);
            std::swap(y1, y2);
        }
        if (x1 == x2) {
            continue;
        }
        LineSegment segment;
        segment.points = {common::PointF{static_cast<float>(x1), static_cast<float>(y1)},
                          common::PointF{static_cast<float>(x2), static_cast<float>(y2)}};
        segment.box =
            common::Rect{std::min(x1, x2), std::min(y1, y2), std::abs(x2 - x1), std::abs(y2 - y1)};
        segment.residual = residual;
        out.push_back(std::move(segment));
    }
    return out;
}

} // namespace

void detect_pair_slides(const cv::Mat& pair_clean, double deg, const std::vector<NoteHead>& heads,
                        const StaffSymbolOptions::Slides& options,
                        const std::vector<Accidental>& accidentals, std::vector<StaffSlide>& out) {
    std::vector<int> order(heads.size());
    for (std::size_t index = 0; index < heads.size(); ++index) {
        order[index] = static_cast<int>(index);
    }
    std::sort(order.begin(), order.end(), [&heads](int left, int right) {
        if (heads[left].cx != heads[right].cx) {
            return heads[left].cx < heads[right].cx;
        }
        if (heads[left].cy != heads[right].cy) {
            return heads[left].cy < heads[right].cy;
        }
        return left < right;
    });
    const double min_length = std::max(4.0, options.min_length_deg * deg);
    const int pad_x = std::max(1, static_cast<int>(std::lround(kPairRoiPadXDeg * deg)));
    const int pad_y = std::max(2, static_cast<int>(std::lround(kPairRoiPadYDeg * deg)));
    const double min_head_dx = options.merge_gap_deg * deg; // 同和弦/太近的符头不成对
    const double face_gap = kPairFaceGapDeg * deg;
    struct Proposed {
        StaffSlide slide;
        double cost{0.0};
    };
    std::vector<Proposed> proposed;
    for (std::size_t a = 0; a < order.size(); ++a) {
        for (std::size_t b = a + 1; b < order.size(); ++b) {
            const int left_index = order[a];
            const int right_index = order[b];
            const NoteHead& left = heads[static_cast<std::size_t>(left_index)];
            const NoteHead& right = heads[static_cast<std::size_t>(right_index)];
            const double head_dx = static_cast<double>(right.cx) - left.cx;
            if (head_dx < std::max(min_head_dx, min_length)) {
                continue;
            }
            const int roi_x =
                std::clamp(static_cast<int>(std::floor(left.cx)) - pad_x, 0, pair_clean.cols - 1);
            const int roi_x1 = std::clamp(static_cast<int>(std::ceil(right.cx)) + pad_x + 1,
                                          roi_x + 1, pair_clean.cols);
            const double min_cy = std::min(left.cy, right.cy);
            const double max_cy = std::max(left.cy, right.cy);
            const int roi_y =
                std::clamp(static_cast<int>(std::floor(min_cy)) - pad_y, 0, pair_clean.rows - 1);
            const int roi_y1 = std::clamp(static_cast<int>(std::ceil(max_cy)) + pad_y + 1,
                                          roi_y + 1, pair_clean.rows);
            const cv::Rect roi(roi_x, roi_y, roi_x1 - roi_x, roi_y1 - roi_y);
            const cv::Mat local = pair_clean(roi).clone();
            std::vector<LineSegment> segments = line_segments(local, roi_x, roi_y, deg, options);
            merge_collinear_segments(segments, deg, options);
            const LineSegment* best = nullptr;
            double best_cost = 0.0;
            for (const LineSegment& segment : segments) {
                // 被 ROI 边界截断的连通域是别的长弧/长线穿过本 ROI 的片段，不是本对符头之间
                // 的滑线（真滑线两端止于符头框附近，不触 ROI 边）。v4 bar28 整小节 slur 尾段
                // 被截成 6→7 “滑线”正是这种情况。
                if (segment.box.x <= roi.x || segment.box.x1() >= roi.x + roi.width ||
                    segment.box.y <= roi.y || segment.box.y1() >= roi.y + roi.height) {
                    continue;
                }
                if (std::hypot(static_cast<double>(segment.box.width),
                               static_cast<double>(segment.box.height)) <
                        options.pair_min_length_deg * deg &&
                    accidental_gap(segment.box, accidentals) > kAccidentalGapDeg * deg) {
                    continue;
                }
                if (!endpoint_near_head(left, segment.points.front(), deg, options) ||
                    !endpoint_near_head(right, segment.points.back(), deg, options)) {
                    continue;
                }
                if (segment.points.front().x > left.box.x1() + face_gap ||
                    segment.points.back().x < right.box.x - face_gap) {
                    continue;
                }
                // 端点必须真的落在该对符头的左右两侧（不允许同一符头或反向配对）。
                if (segment.points.front().x >= segment.points.back().x) {
                    continue;
                }
                if (best == nullptr || segment.residual < best->residual) {
                    best = &segment;
                    best_cost = box_distance(left, segment.points.front()) +
                                box_distance(right, segment.points.back());
                }
            }
            if (best == nullptr) {
                continue;
            }
            StaffSlide slide;
            slide.from_head = left_index;
            slide.to_head = right_index;
            slide.box = best->box;
            slide.points = best->points;
            proposed.push_back(Proposed{std::move(slide), best_cost});
        }
    }
    // 同一段墨迹可能同时落在多个符头对的容差内（和弦/邻近符头）：按端点距离优先，
    // 框高度重合的候选只保留一条，避免同一滑线重复成多个 pair。
    std::sort(proposed.begin(), proposed.end(), [](const Proposed& a, const Proposed& b) {
        if (a.cost != b.cost) {
            return a.cost < b.cost;
        }
        if (a.slide.box.x != b.slide.box.x) {
            return a.slide.box.x < b.slide.box.x;
        }
        if (a.slide.from_head != b.slide.from_head) {
            return a.slide.from_head < b.slide.from_head;
        }
        return a.slide.to_head < b.slide.to_head;
    });
    for (Proposed& item : proposed) {
        bool duplicate = false;
        for (const StaffSlide& kept : out) {
            if (rect_overlap_ratio(item.slide.box, kept.box) >= kPairDuplicateOverlapRatio) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            out.push_back(std::move(item.slide));
        }
    }
}

} // namespace aiaomr::measure::detail::staff
