#include "../../internal/dot_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

// 附点：候选是全图小圆点（擦谱线后连通块）；音符附点只在已检出符头的**右侧**窗口关联，
// 不做整格扫描。休止附点复用同一候选集合（见 rest_dots.cpp）。
namespace aiaomr::measure::detail::staff {
namespace {

// 圆点填充率下限：实心点（含抗锯齿）墨面积约占 bbox 的 0.55–0.80；空心小环/标点
// 只有轮廓，fill 明显低于 0.45。真实墨面积取连通域像素数，不再用 bbox 面积冒充。
constexpr double kMinFillRatio = 0.45;

bool size_accepted(const DotCandidate& candidate, double deg,
                   const StaffSymbolOptions::Dots& options) {
    const double width_deg = candidate.box.width / deg;
    const double height_deg = candidate.box.height / deg;
    if (width_deg < options.width_min_deg || width_deg > options.width_max_deg ||
        height_deg < options.height_min_deg || height_deg > options.height_max_deg) {
        return false;
    }
    // 尺寸带的面积闸按 bbox 包络判断；真实墨面积只用于下面的填充率闸。
    const double area_deg2 =
        static_cast<double>(candidate.box.area()) / (deg * deg);
    if (area_deg2 < options.area_min_deg2 || area_deg2 > options.area_max_deg2) {
        return false;
    }
    const double aspect = static_cast<double>(candidate.box.width) /
                          std::max(1, candidate.box.height);
    if (aspect < options.aspect_min || aspect > options.aspect_max) {
        return false;
    }
    return true;
}

double expected_dot_y(const NoteHead& head, double deg, const StaffSymbolOptions::Dots& options) {
    if (head.position == NoteHeadPosition::kOnLine) {
        return static_cast<double>(head.cy) - options.line_dot_offset_deg * deg;
    }
    return static_cast<double>(head.cy);
}

// 附点相对符头的尺寸下限（自 writers 二次判定下沉）：真附点宽约 0.29–0.45 倍符头宽、
// 高约 0.35–0.50 倍；梁边碎屑 3×4/3×5px 只有约 0.14–0.19 倍宽，绝对 deg 尺寸带挡不住。
// 不照搬 writers 的 dx≤0.7deg 上限：staff_gallery 真附点距符头右缘 1.2–1.3deg，会漏 4 个；
// 水平/纵向关联继续由 Dots 选项的窗口与线上偏移控制（writers 旧窗口只会再筛掉真附点）。
constexpr double kMinDotHeadSizeRatio = 0.25;

bool dot_fits_head(const DotCandidate& candidate, const NoteHead& head) {
    const double min_width =
        kMinDotHeadSizeRatio * static_cast<double>(std::max(1, head.box.width));
    const double min_height =
        kMinDotHeadSizeRatio * static_cast<double>(std::max(1, head.box.height));
    return static_cast<double>(candidate.box.width) >= min_width &&
           static_cast<double>(candidate.box.height) >= min_height;
}

}  // namespace

std::vector<DotCandidate> collect_dot_candidates(const cv::Mat& binary, double deg,
                                                 const std::vector<float>& staff_lines,
                                                 const StaffSymbolOptions::Dots& options) {
    std::vector<DotCandidate> candidates;
    if (binary.empty() || deg <= 0.0) {
        return candidates;
    }
    const cv::Mat glyph_ink = glyph_ink_without_staff_lines(binary, staff_lines);
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(glyph_ink, labels, stats, centroids, 8,
                                                       CV_32S);
    for (int index = 1; index < count; ++index) {
        DotCandidate candidate;
        candidate.box = common::Rect{stats.at<int>(index, cv::CC_STAT_LEFT),
                                     stats.at<int>(index, cv::CC_STAT_TOP),
                                     stats.at<int>(index, cv::CC_STAT_WIDTH),
                                     stats.at<int>(index, cv::CC_STAT_HEIGHT)};
        if (!size_accepted(candidate, deg, options)) {
            continue;
        }
        // 圆点填充率明显高于空心环/细笔画/切线碎片：用连通域真实墨面积，
        // 而非 box.area()/bbox 面积（后者恒为 1，等于没写）。
        const int ink_area = stats.at<int>(index, cv::CC_STAT_AREA);
        const double fill_ratio =
            static_cast<double>(ink_area) /
            static_cast<double>(std::max(1, candidate.box.width * candidate.box.height));
        if (fill_ratio < kMinFillRatio) {
            continue;
        }
        candidate.ink_area = ink_area;
        candidate.fill_ratio = fill_ratio;
        candidate.center_x = centroids.at<double>(index, 0);
        candidate.center_y = centroids.at<double>(index, 1);
        candidates.push_back(candidate);
    }
    return candidates;
}

void detect_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                 std::vector<NoteHead>& noteheads,
                 const StaffSymbolOptions::Dots& options, std::vector<DotMark>& dots) {
    dots.clear();
    if (binary.empty() || deg <= 0.0 || noteheads.empty()) {
        return;
    }
    std::vector<DotCandidate> candidates = collect_dot_candidates(binary, deg, staff_lines,
                                                                  options);
    if (candidates.empty()) {
        return;
    }

    const double dx_min = options.notehead_dx_min_deg * deg;
    const double dx_max = options.notehead_dx_max_deg * deg;
    const double dy_max = options.notehead_dy_max_deg * deg;
    const int margin = static_cast<int>(std::lround(0.10 * deg));
    for (std::size_t head_index = 0; head_index < noteheads.size(); ++head_index) {
        NoteHead& head = noteheads[head_index];
        const double target_y = expected_dot_y(head, deg, options);
        const int x0 = static_cast<int>(std::ceil(head.cx + dx_min));
        const int x1 = static_cast<int>(std::floor(head.cx + dx_max));
        const int y0 = static_cast<int>(std::floor(target_y - dy_max));
        const int y1 = static_cast<int>(std::ceil(target_y + dy_max));
        if (x1 - x0 < 1 || y1 - y0 < 1) {
            continue;
        }
        std::vector<std::size_t> matched;
        for (std::size_t index = 0; index < candidates.size(); ++index) {
            const DotCandidate& candidate = candidates[index];
            if (candidate.used || candidate.box.x < x0 - margin ||
                candidate.box.x1() > x1 + margin || candidate.box.y1() < y0 - margin ||
                candidate.box.y > y1 + margin) {
                continue;
            }
            if (!dot_fits_head(candidate, head)) {
                continue;
            }
            if (std::abs(candidate.center_y - target_y) > dy_max) {
                continue;
            }
            matched.push_back(index);
        }
        if (matched.empty()) {
            continue;
        }
        std::stable_sort(matched.begin(), matched.end(), [&](std::size_t left, std::size_t right) {
            return std::abs(candidates[left].center_x - head.cx) <
                   std::abs(candidates[right].center_x - head.cx);
        });
        const std::size_t take = std::min(
            matched.size(), static_cast<std::size_t>(std::max(1, options.max_dots_per_note)));
        for (std::size_t k = 0; k < take; ++k) {
            DotCandidate& candidate = candidates[matched[k]];
            candidate.used = true;
            DotMark mark;
            mark.box = candidate.box;
            mark.notehead_index = static_cast<int>(head_index);
            mark.center_x = static_cast<float>(candidate.center_x);
            mark.center_y = static_cast<float>(candidate.center_y);
            mark.confidence = 0.9f;
            dots.push_back(mark);
            ++head.dot_count;
        }
        head.dotted = head.dot_count > 0;
    }
    std::stable_sort(dots.begin(), dots.end(), [](const DotMark& left, const DotMark& right) {
        return left.box.x < right.box.x;
    });
}

}  // namespace aiaomr::measure::detail::staff
