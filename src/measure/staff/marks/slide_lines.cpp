#include "slide_lines.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::staff {
namespace {

double segment_angle(const SlideLineSegment& segment) {
    const double dx = segment.points.back().x - segment.points.front().x;
    const double dy = segment.points.back().y - segment.points.front().y;
    return std::atan2(std::abs(dy), std::abs(dx)) * 180.0 / std::acos(-1.0);
}

double endpoint_distance(const common::PointF& a, const common::PointF& b) {
    return std::hypot(static_cast<double>(a.x) - b.x, static_cast<double>(a.y) - b.y);
}

} // namespace

// 共线残段合并：V 视频帧里滑线在谱线交叉处会被 glyph_ink_without_staff_lines 切断
// （tenshi cell98 的 sl. 被切成 3 段），沿同一直线、间隔 <= merge_gap_deg 的段拼回一条。
void merge_collinear_slide_lines(std::vector<SlideLineSegment>& segments, double deg,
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
                SlideLineSegment merged;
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

// 从整格 mask 的 8 连通域里找细直线候选：尺寸/填充率/厚度/角度门 + 90 分位残差。
std::vector<SlideLineSegment> fit_slide_lines(const cv::Mat& mask, double deg,
                                              const StaffSymbolOptions::Slides& options) {
    std::vector<SlideLineSegment> out;
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int components =
        cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8, CV_32S);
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
                    points.emplace_back(x + column, y + row);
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
        SlideLineSegment segment;
        segment.points = {common::PointF{static_cast<float>(x1), static_cast<float>(y1)},
                          common::PointF{static_cast<float>(x2), static_cast<float>(y2)}};
        segment.box =
            common::Rect{std::min(x1, x2), std::min(y1, y2), std::abs(x2 - x1), std::abs(y2 - y1)};
        segment.residual = residual;
        out.push_back(std::move(segment));
    }
    return out;
}

} // namespace aiaomr::measure::detail::staff
