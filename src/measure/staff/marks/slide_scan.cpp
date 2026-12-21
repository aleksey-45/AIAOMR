#include "slide_scan.hpp"
#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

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
        const auto [dx, dy] = head_point_gap(heads[index], point);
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
    std::vector<SlideLineSegment> lines = fit_slide_lines(clean, 0, 0, deg, options);
    // sl. 的长滑线会被谱线切断成几段；沿同一直线、间隔很小的段合并成一整条。
    merge_collinear_slide_lines(lines, deg, options);
    std::vector<StaffSlide> segments;
    segments.reserve(lines.size());
    for (const SlideLineSegment& line : lines) {
        StaffSlide segment;
        segment.box = line.box;
        segment.points = line.points;
        segments.push_back(std::move(segment));
    }
    std::sort(segments.begin(), segments.end(), [](const StaffSlide& a, const StaffSlide& b) {
        return a.points.front().x < b.points.front().x;
    });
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
