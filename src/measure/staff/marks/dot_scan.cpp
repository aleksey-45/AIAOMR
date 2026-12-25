#include "../../internal/dot_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <utility>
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

// 单候选接受闸：从连通域统计行填 box/ink_area/fill_ratio/质心，并检查尺寸带与真实墨填充率。
bool accept_dot_candidate(DotCandidate& candidate, const cv::Mat& stats, const cv::Mat& centroids,
                          int index, double deg, const StaffSymbolOptions::Dots& options,
                          const common::Rect& bounds) {
    candidate.box = common::Rect{bounds.x + stats.at<int>(index, cv::CC_STAT_LEFT),
                                 bounds.y + stats.at<int>(index, cv::CC_STAT_TOP),
                                 stats.at<int>(index, cv::CC_STAT_WIDTH),
                                 stats.at<int>(index, cv::CC_STAT_HEIGHT)};
    const double width_deg = candidate.box.width / deg;
    const double height_deg = candidate.box.height / deg;
    const double area_deg2 = static_cast<double>(candidate.box.area()) / (deg * deg);
    const double aspect =
        static_cast<double>(candidate.box.width) / std::max(1, candidate.box.height);
    // 尺寸带（宽/高/bbox 面积/长宽比）按 deg 归一，面积闸用 bbox 包络；
    // 填充率用连通域真实墨面积（CC_STAT_AREA），不拿 bbox 面积冒充。
    const int ink_area = stats.at<int>(index, cv::CC_STAT_AREA);
    const double fill_ratio =
        static_cast<double>(ink_area) /
        static_cast<double>(std::max(1, candidate.box.width * candidate.box.height));
    if (width_deg < options.width_min_deg || width_deg > options.width_max_deg ||
        height_deg < options.height_min_deg || height_deg > options.height_max_deg ||
        area_deg2 < options.area_min_deg2 || area_deg2 > options.area_max_deg2 ||
        aspect < options.aspect_min || aspect > options.aspect_max || fill_ratio < kMinFillRatio) {
        return false;
    }
    candidate.ink_area = ink_area;
    candidate.fill_ratio = fill_ratio;
    candidate.center_x = bounds.x + centroids.at<double>(index, 0);
    candidate.center_y = bounds.y + centroids.at<double>(index, 1);
    return true;
}

// 附点相对符头的尺寸下限（自 writers 二次判定下沉）：真附点宽约 0.29–0.45 倍符头宽、
// 高约 0.35–0.50 倍；梁边碎屑 3×4/3×5px 只有约 0.14–0.19 倍宽，绝对 deg 尺寸带挡不住。
// 不照搬 writers 的 dx≤0.7deg 上限：staff_gallery 真附点距符头右缘 1.2–1.3deg，会漏 4 个；
// 水平/纵向关联继续由 Dots 选项的窗口与线上偏移控制（writers 旧窗口只会再筛掉真附点）。
constexpr double kMinDotHeadSizeRatio = 0.25;

// 单符头匹配并消费附点：x 索引从窗口左缘 lower_bound 起扫（x 窗口以 anchor_cx 为基准，
// 单音=自身 cx，和弦=组内最右头 cx；保留旧 x/y 窗口 + margin、相对头尺寸与
// |center_y-target_y| 闸），按 (|center_x-anchor_cx|, 原候选下标) 排序取
// max_dots_per_note 个并标 used；下标 tie 等价旧实现按原顺序 stable_sort。
void match_dots_for_head(std::vector<DotCandidate>& candidates,
                         const std::vector<std::size_t>& x_order, NoteHead& head,
                         std::size_t head_index, double anchor_cx, double deg,
                         const StaffSymbolOptions::Dots& options, std::vector<DotMark>& dots) {
    const double dy_max = options.notehead_dy_max_deg * deg;
    const int margin = static_cast<int>(std::lround(0.10 * deg));
    const double target_y = head.position == NoteHeadPosition::kOnLine
                                ? static_cast<double>(head.cy) - options.line_dot_offset_deg * deg
                                : static_cast<double>(head.cy);
    const int x0 = static_cast<int>(std::ceil(anchor_cx + options.notehead_dx_min_deg * deg));
    const int x1 = static_cast<int>(std::floor(anchor_cx + options.notehead_dx_max_deg * deg));
    const int y0 = static_cast<int>(std::floor(target_y - dy_max));
    const int y1 = static_cast<int>(std::ceil(target_y + dy_max));
    if (x1 - x0 < 1 || y1 - y0 < 1) {
        return;
    }
    const double min_dot_width =
        kMinDotHeadSizeRatio * static_cast<double>(std::max(1, head.box.width));
    const double min_dot_height =
        kMinDotHeadSizeRatio * static_cast<double>(std::max(1, head.box.height));
    const auto first =
        std::lower_bound(x_order.begin(), x_order.end(), x0 - margin,
                         [&](std::size_t index, int key) { return candidates[index].box.x < key; });
    std::vector<std::pair<double, std::size_t>> matched;
    for (auto it = first; it != x_order.end() && candidates[*it].box.x <= x1 + margin; ++it) {
        const std::size_t index = *it;
        const DotCandidate& candidate = candidates[index];
        if (candidate.used || candidate.box.x1() > x1 + margin ||
            candidate.box.y1() < y0 - margin || candidate.box.y > y1 + margin ||
            static_cast<double>(candidate.box.width) < min_dot_width ||
            static_cast<double>(candidate.box.height) < min_dot_height ||
            std::abs(candidate.center_y - target_y) > dy_max) {
            continue;
        }
        matched.emplace_back(std::abs(candidate.center_x - anchor_cx), index);
    }
    if (matched.empty()) {
        return;
    }
    // 键 = (距离, 原下标)：距离相等按原顺序，等价旧 stable_sort 的 tie。
    std::sort(matched.begin(), matched.end());
    const std::size_t take =
        std::min(matched.size(), static_cast<std::size_t>(std::max(1, options.max_dots_per_note)));
    for (std::size_t k = 0; k < take; ++k) {
        DotCandidate& candidate = candidates[matched[k].second];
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

}  // namespace

std::vector<DotCandidate> collect_dot_candidates_from_ink(const cv::Mat& glyph_ink, double deg,
                                                          const StaffSymbolOptions::Dots& options) {
    std::vector<DotCandidate> candidates;
    if (glyph_ink.empty() || deg <= 0.0) {
        return candidates;
    }
    // 连通域只需覆盖有墨的紧 bbox；空白边距不产生组件，裁掉后组件顺序/坐标不变。
    const common::Rect bounds = ink_bounding_rect(glyph_ink);
    if (bounds.empty()) {
        return candidates;
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const cv::Rect roi(bounds.x, bounds.y, bounds.width, bounds.height);
    const int count =
        cv::connectedComponentsWithStats(glyph_ink(roi), labels, stats, centroids, 8, CV_32S);
    for (int index = 1; index < count; ++index) {
        DotCandidate candidate;
        if (accept_dot_candidate(candidate, stats, centroids, index, deg, options, bounds)) {
            candidates.push_back(candidate);
        }
    }
    return candidates;
}

std::vector<DotCandidate> collect_dot_candidates(const cv::Mat& binary, double deg,
                                                 const std::vector<float>& staff_lines,
                                                 const StaffSymbolOptions::Dots& options) {
    if (binary.empty() || deg <= 0.0) {
        return {};
    }
    return collect_dot_candidates_from_ink(glyph_ink_without_staff_lines(binary, staff_lines), deg,
                                           options);
}

void detect_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                 std::vector<NoteHead>& noteheads, const StaffSymbolOptions::Dots& options,
                 std::vector<DotMark>& dots) {
    dots.clear();
    if (binary.empty() || deg <= 0.0 || noteheads.empty()) {
        return;
    }
    detect_dots(collect_dot_candidates(binary, deg, staff_lines, options), deg, noteheads,
                std::vector<Stem>{}, options, dots);
}

void detect_dots(std::vector<DotCandidate> candidates, double deg, std::vector<NoteHead>& noteheads,
                 const std::vector<Stem>& stems, const StaffSymbolOptions::Dots& options,
                 std::vector<DotMark>& dots) {
    dots.clear();
    if (candidates.empty() || deg <= 0.0 || noteheads.empty()) {
        return;
    }
    // 候选按 box.x 升序建索引（下标保留原顺序），逐符头窗口用 lower_bound 定位左缘。
    std::vector<std::size_t> x_order(candidates.size());
    std::iota(x_order.begin(), x_order.end(), std::size_t{0});
    std::sort(x_order.begin(), x_order.end(), [&](std::size_t left, std::size_t right) {
        return candidates[left].box.x < candidates[right].box.x;
    });
    // 和弦 dot 列以组内最右头（最大 cx）为水平锚点：错位二度中位于符干左侧的成员
    // 不再因自身 cx 偏左而漏掉右侧 dot 列；y 仍按各自头的 target_y 匹配。
    std::vector<float> anchors(noteheads.size());
    for (std::size_t index = 0; index < noteheads.size(); ++index) {
        anchors[index] = noteheads[index].cx;
    }
    for (const Stem& stem : stems) {
        float rightmost_cx = -1.0f;
        for (const int member : stem.notehead_indices) {
            if (member >= 0 && static_cast<std::size_t>(member) < noteheads.size()) {
                rightmost_cx =
                    std::max(rightmost_cx, noteheads[static_cast<std::size_t>(member)].cx);
            }
        }
        if (rightmost_cx < 0.0f) {
            continue;
        }
        for (const int member : stem.notehead_indices) {
            if (member >= 0 && static_cast<std::size_t>(member) < noteheads.size()) {
                anchors[static_cast<std::size_t>(member)] = rightmost_cx;
            }
        }
    }
    for (std::size_t head_index = 0; head_index < noteheads.size(); ++head_index) {
        match_dots_for_head(candidates, x_order, noteheads[head_index], head_index,
                            anchors[head_index], deg, options, dots);
    }
    std::stable_sort(dots.begin(), dots.end(), [](const DotMark& left, const DotMark& right) {
        return left.box.x < right.box.x;
    });
}

}  // namespace aiaomr::measure::detail::staff
