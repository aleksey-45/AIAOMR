#include "slide_scan.hpp"
#include "geometry.hpp"
#include "slide_pair_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

// staff 侧滑音斜线检测（两条独立路径）：
//   1) 符头对引导（slide_pair_scan.cpp）：两个符头 ROI 内抹掉谱线/符干/梁/尾/符头/临时
//      记号后找细直线连通域，输出两端贴不同符头的 pair 候选。
//   2) 单侧斜线（本文件）：保留整格连通域路径（不抹符头），只收一端（或两端同一符头）
//      关联的斜线；两端落在不同符头的交给路径 1，避免同一条墨迹或弧片段被重复/错配。
// 所有坐标都是 staff 裁片像素；长度/间隙单位 deg（五线间距）。
namespace aiaomr::measure::detail::staff {
namespace {

// 单侧斜线端点只补 1deg 内的缺口（实测 v4 延长量 ≤3px）；旧 4deg 会把小残片走成长假斜线。
constexpr double kSingleExtendDeg = 1.0;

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

// 整格连通域的单侧斜线：保留旧路径语义（不抹符头）；关联到两个不同符头的交给路径 1。
void detect_single_sided_slides(const cv::Mat& ink, const cv::Mat& clean, double deg,
                                const std::vector<NoteHead>& heads,
                                const StaffSymbolOptions::Slides& options,
                                std::vector<StaffSlide>& out) {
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
        // 与 pair 路径同一口径：90 分位垂距 <= max_residual（抗笔画端部 1px 毛刺）。
        const std::size_t residual_index = static_cast<std::size_t>(
            static_cast<double>(distances.size() - 1) * kSlideResidualPercentileRatio);
        std::nth_element(distances.begin(),
                         distances.begin() + static_cast<std::ptrdiff_t>(residual_index),
                         distances.end());
        if (distances[residual_index] > max_residual) {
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
        StaffSlide segment;
        segment.points = {common::PointF{static_cast<float>(x1), static_cast<float>(y1)},
                          common::PointF{static_cast<float>(x2), static_cast<float>(y2)}};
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
        // 延长前先看原始连通域：两端已分别贴住两个不同符头的是 pair 滑线，交给路径 1；
        // 否则沿原墨迹延长会把一条普通 pair 滑线（或弧端小残片）走成很长的“单侧斜线”。
        const int pre_from = nearest_head(heads, slide.points.front(), deg, options);
        const int pre_to = nearest_head(heads, slide.points.back(), deg, options);
        if (pre_from < 0 && pre_to < 0) {
            continue;
        }
        if (pre_from >= 0 && pre_to >= 0 && pre_from != pre_to) {
            continue;
        }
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
        // 两端落在两个不同符头的滑线交给符头对路径（避免与路径 1 重复或错配）。
        if (slide.from_head >= 0 && slide.to_head >= 0 && slide.from_head != slide.to_head) {
            continue;
        }
        out.push_back(std::move(slide));
    }
}

} // namespace

void detect_staff_slides(const cv::Mat& ink, double deg, const std::vector<float>& staff_lines,
                         const std::vector<NoteHead>& heads, const std::vector<Stem>& stems,
                         const std::vector<BeamMark>& beams, const std::vector<FlagMark>& flags,
                         const StaffSymbolOptions::Slides& options, std::vector<StaffSlide>& out,
                         const std::vector<Accidental>& accidentals) {
    out.clear();
    if (ink.empty() || !(deg > 0.0) || heads.empty()) {
        return;
    }
    if (ink.type() != CV_8UC1) {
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

    // 路径 2：单侧斜线（不抹符头）。
    detect_single_sided_slides(ink, clean, deg, heads, options, out);

    // 路径 1：符头对引导。先复制一份抹掉全部符头框与临时记号框的墨图，让贴住符头的滑线
    // 形成独立连通域；被 ♯/♮ 打断的残段也才能被 ROI 捕获。
    cv::Mat pair_clean = clean.clone();
    for (const NoteHead& head : heads) {
        blank_rect(pair_clean, expanded(head.box, pair_clean.cols, pair_clean.rows));
    }
    for (const Accidental& accidental : accidentals) {
        blank_rect(pair_clean, expanded(accidental.box, pair_clean.cols, pair_clean.rows));
    }
    detect_pair_slides(pair_clean, deg, heads, options, accidentals, out);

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
