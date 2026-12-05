#include "slide_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

namespace aiaomr::measure::detail::staff {
namespace {

constexpr int kExpandPx = 1;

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
    return clamp_rect(left - kExpandPx, top - kExpandPx, right + kExpandPx + 1,
                      bottom + kExpandPx + 1, width, height);
}

int nearest_head(const std::vector<NoteHead>& heads, const common::PointF& point, double deg,
                 const StaffSymbolOptions::Slides& options) {
    const double max_dx = options.head_gap_x_deg * deg;
    const double max_dy = options.head_gap_y_deg * deg;
    int best = -1;
    double best_distance = 1e18;
    for (std::size_t index = 0; index < heads.size(); ++index) {
        const NoteHead& head = heads[index];
        const double dx = std::max({static_cast<double>(head.box.x) - point.x,
                                    static_cast<double>(point.x) - head.box.x1(), 0.0});
        const double dy = std::max({static_cast<double>(head.box.y) - point.y,
                                    static_cast<double>(point.y) - head.box.y1(), 0.0});
        if (dx > max_dx || dy > max_dy) {
            continue;
        }
        const double distance = dx * dx + dy * dy;
        if (distance < best_distance) {
            best_distance = distance;
            best = static_cast<int>(index);
        }
    }
    return best;
}

bool overlaps_head(const common::Rect& box, const std::vector<NoteHead>& heads, int area,
                   const StaffSymbolOptions::Slides& options) {
    for (const NoteHead& head : heads) {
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

double angle_of(const StaffSlide& slide) {
    const double dx = slide.points.back().x - slide.points.front().x;
    const double dy = slide.points.back().y - slide.points.front().y;
    return std::atan2(std::abs(dy), std::abs(dx)) * 180.0 / std::acos(-1.0);
}

double endpoint_gap(const StaffSlide& left, const StaffSlide& right) {
    const double dx = right.points.front().x - left.points.back().x;
    const double dy = right.points.front().y - left.points.back().y;
    return std::hypot(dx, dy);
}

bool mergeable(const StaffSlide& left, const StaffSlide& right, double deg,
               const StaffSymbolOptions::Slides& options) {
    if (std::abs(angle_of(left) - angle_of(right)) > options.merge_angle_tol_deg) {
        return false;
    }
    const double gap = endpoint_gap(left, right);
    return gap <= std::max(4.0, options.merge_gap_deg * deg);
}

StaffSlide merge_slides(const StaffSlide& left, const StaffSlide& right) {
    StaffSlide merged;
    merged.points = {left.points.front(), left.points.back()};
    merged.points.push_back(right.points.front());
    merged.points.push_back(right.points.back());
    std::sort(merged.points.begin(), merged.points.end(),
              [](const common::PointF& a, const common::PointF& b) {
                  if (a.x != b.x) {
                      return a.x < b.x;
                  }
                  return a.y < b.y;
              });
    const common::PointF first = merged.points.front();
    const common::PointF last = merged.points.back();
    merged.points = {first, last};
    merged.box = common::Rect{static_cast<int>(std::floor(first.x)),
                              static_cast<int>(std::floor(std::min(first.y, last.y))),
                              std::max(1, static_cast<int>(std::ceil(last.x - first.x))),
                              std::max(1, static_cast<int>(std::ceil(std::abs(last.y - first.y))))};
    return merged;
}

common::PointF extend_endpoint(const cv::Mat& ink, const common::PointF& start,
                               const common::PointF& direction, int sign, double deg) {
    const double norm = std::hypot(direction.x, direction.y);
    if (!(norm > 1e-6)) {
        return start;
    }
    const common::PointF unit{direction.x / static_cast<float>(norm),
                              direction.y / static_cast<float>(norm)};
    const int max_steps = std::max(2, static_cast<int>(std::lround(4.0 * deg)));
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

void detect_staff_slides(const cv::Mat& ink, double deg, const std::vector<float>& staff_lines,
                         const std::vector<NoteHead>& heads, const std::vector<Stem>& stems,
                         const std::vector<BeamMark>& beams, const std::vector<FlagMark>& flags,
                         const StaffSymbolOptions::Slides& options, std::vector<StaffSlide>& out) {
    out.clear();
    if (ink.empty() || !(deg > 0.0) || heads.empty()) {
        return;
    }
    cv::Mat clean = glyph_ink_without_staff_lines(ink, staff_lines);
    for (const Stem& stem : stems) {
        blank_rect(clean, expanded(stem.box, clean.cols, clean.rows));
    }
    for (const BeamMark& beam : beams) {
        blank_rect(clean, beam_box(beam, clean.cols, clean.rows));
    }
    for (const FlagMark& flag : flags) {
        blank_rect(clean, expanded(flag.box, clean.cols, clean.rows));
    }

    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int components =
        cv::connectedComponentsWithStats(clean, labels, stats, centroids, 8, CV_32S);
    std::vector<StaffSlide> segments;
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
        int first = 0;
        int last = 0;
        double min_projection = 1e18;
        double max_projection = -1e18;
        double max_distance = 0.0;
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
            max_distance = std::max(max_distance, std::abs(dx * vy - dy * vx));
        }
        if (max_distance > max_residual) {
            continue;
        }
        const int x1 = points[first].x;
        const int y1 = points[first].y;
        const int x2 = points[last].x;
        const int y2 = points[last].y;
        if (x1 == x2) {
            continue;
        }
        const double angle = std::atan2(std::abs(static_cast<double>(y2 - y1)),
                                        std::abs(static_cast<double>(x2 - x1))) *
                             180.0 / std::acos(-1.0);
        if (angle < options.min_angle_deg || angle > options.max_angle_deg) {
            continue;
        }
        StaffSlide segment;
        segment.points = {common::PointF{static_cast<float>(x1), static_cast<float>(y1)},
                          common::PointF{static_cast<float>(x2), static_cast<float>(y2)}};
        if (segment.points.front().x > segment.points.back().x) {
            std::swap(segment.points.front(), segment.points.back());
        }
        segment.box =
            common::Rect{std::min(x1, x2), std::min(y1, y2), std::abs(x2 - x1), std::abs(y2 - y1)};
        segments.push_back(std::move(segment));
    }
    std::sort(segments.begin(), segments.end(), [](const StaffSlide& a, const StaffSlide& b) {
        return a.points.front().x < b.points.front().x;
    });
    // sl. 的长滑线会被谱线切断成几段；沿同一直线、间隔很小的段合并成一整条。
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t i = 0; i < segments.size() && !changed; ++i) {
            for (std::size_t j = 0; j < segments.size(); ++j) {
                if (i == j || !mergeable(segments[i], segments[j], deg, options)) {
                    continue;
                }
                segments[i] = merge_slides(segments[i], segments[j]);
                segments.erase(segments.begin() + static_cast<std::ptrdiff_t>(j));
                changed = true;
                break;
            }
        }
    }
    for (StaffSlide slide : segments) {
        const common::PointF direction{slide.points.back().x - slide.points.front().x,
                                       slide.points.back().y - slide.points.front().y};
        const common::PointF extended_front =
            extend_endpoint(ink, slide.points.front(), direction, -1, deg);
        const common::PointF extended_back =
            extend_endpoint(ink, slide.points.back(), direction, 1, deg);
        slide.points.front() = extended_front;
        slide.points.back() = extended_back;
        slide.box = common::Rect{
            static_cast<int>(std::floor(extended_front.x)),
            static_cast<int>(std::floor(std::min(extended_front.y, extended_back.y))),
            std::max(1, static_cast<int>(std::ceil(extended_back.x - extended_front.x))),
            std::max(1, static_cast<int>(std::ceil(std::abs(extended_back.y - extended_front.y))))};
        if (overlaps_head(slide.box, heads, slide.box.width * slide.box.height, options)) {
            continue;
        }
        slide.from_head = nearest_head(heads, slide.points.front(), deg, options);
        slide.to_head = nearest_head(heads, slide.points.back(), deg, options);
        if (slide.from_head < 0 && slide.to_head < 0) {
            continue;
        }
        out.push_back(std::move(slide));
    }
    std::sort(out.begin(), out.end(),
              [](const StaffSlide& a, const StaffSlide& b) { return a.box.x < b.box.x; });
}

} // namespace aiaomr::measure::detail::staff
