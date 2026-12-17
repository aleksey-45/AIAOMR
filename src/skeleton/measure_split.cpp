#include "measure_split_internal.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace aiaomr::skeleton::detail {
namespace {

bool row_matches_line(int y, const std::vector<float>& line_ys, int pad) {
    for (const float line_y : line_ys) {
        if (std::abs(y - static_cast<int>(std::lround(line_y))) <= pad) {
            return true;
        }
    }
    return false;
}

} // namespace

RepeatSide repeat_side(const Gray& gray, double cut, const SystemCore& system,
                       const Cluster& cluster, double deg, const SkeletonThresholds& thresholds) {
    const int reach = static_cast<int>(std::lround(thresholds.common.repeat_dot_reach_deg * deg));
    const double staff_top = system.staff_lines.front();
    const double staff_bottom = system.staff_lines.back();
    // split 的圆点窗：reach 取整像素，左窗含簇前邻列、右窗含 reach 外端；行按圆整带顶相对坐标。
    const bool left =
        count_repeat_dots(gray, cut, staff_top, staff_bottom, RepeatDotRowFrame::kRelativeToBand,
                          cluster.first() - reach, cluster.first(), deg, thresholds) >= 2;
    const bool right =
        count_repeat_dots(gray, cut, staff_top, staff_bottom, RepeatDotRowFrame::kRelativeToBand,
                          cluster.last() + 1, cluster.last() + 1 + reach, deg, thresholds) >= 2;
    if (left && right) {
        return RepeatSide::kBoth;
    }
    if (right) {
        return RepeatSide::kRight;
    }
    if (left) {
        return RepeatSide::kLeft;
    }
    return RepeatSide::kNone;
}

int interior_count(const std::vector<Run>& runs, int x0, int x1, double deg,
                   const SkeletonThresholds& thresholds) {
    const int margin = static_cast<int>(std::lround(thresholds.split.interior_margin_deg * deg));
    int count = 0;
    for (const Run& run : runs) {
        if (run.first > x0 + margin && run.last < x1 - margin) {
            ++count;
        }
    }
    return count;
}

// 尾格内部（去掉谱线/TAB 弦线行与左右边界列）是否有内容墨迹。
bool tail_box_has_content_ink(const Gray& gray, const common::Rect& box,
                              const std::vector<float>& line_ys, double cut, int edge_px) {
    const int x0 = std::clamp(box.x + edge_px, 0, gray.width);
    const int x1 = std::clamp(box.x1() - edge_px, 0, gray.width);
    const int y0 = std::clamp(box.y, 0, gray.height);
    const int y1 = std::clamp(box.y1(), 0, gray.height);
    if (x1 <= x0 || y1 <= y0) {
        return false;
    }
    for (int x = x0; x < x1; ++x) {
        for (int y = y0; y < y1; ++y) {
            if (row_matches_line(y, line_ys, 2)) {
                continue;
            }
            if (static_cast<double>(gray.at(x, y)) < cut) {
                return true;
            }
        }
    }
    return false;
}

// 一段竖直 run（[x_begin,x_end] 列）是否贯穿整页内容高度：整页边框线从内容顶附近一直到
// 内容底附近，竖向覆盖率 >=85%；普通小节线只覆盖谱带，顶/底会留出大片空白。
bool column_run_spans_content(const Gray& gray, int x_begin, int x_end, const common::Rect& content,
                              double cut, int edge_px) {
    if (gray.empty()) {
        return false;
    }
    const int top = std::clamp(content.y, 0, gray.height);
    const int bottom = std::clamp(content.y1(), 0, gray.height);
    const int height = bottom - top;
    if (height < 4) {
        return false;
    }
    const int min_dark = (height * 85 + 99) / 100;
    const int start_x = std::clamp(x_begin, 0, gray.width - 1);
    const int stop_x = std::clamp(x_end, 0, gray.width - 1);
    for (int x = start_x; x <= stop_x; ++x) {
        int dark = 0;
        int first = -1;
        int last = -1;
        for (int y = top; y < bottom; ++y) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++dark;
                if (first < 0) {
                    first = y;
                }
                last = y;
            }
        }
        if (dark >= min_dark && first >= 0 && first <= top + edge_px &&
            last >= bottom - 1 - edge_px) {
            return true;
        }
    }
    return false;
}

// 尾格页面边框伪格判定：两条独立证据同时成立才丢弃尾格。
// - 尾格内部除谱线/TAB 弦线与左右边界列外没有任何内容墨迹；
// - 尾格右边界竖线贯穿整页内容高度（扫描页右缘的整页边框线），而不是只覆盖谱带的小节线。
// 任一不成立就保留：窄尾小节（如 6/8 换拍后的尾格）有音符/休止/TAB 品数墨迹，右边界是
// 普通小节线；空白但右边界只是小节线的真尾格也保留（宁可不丢真小节）。
bool page_border_tail_is_pseudocell(bool tail_has_content_ink, bool right_boundary_spans_page) {
    return !tail_has_content_ink && right_boundary_spans_page;
}

std::vector<common::Rect> find_measure_boxes(const Gray& gray, const SystemCore& system,
                                             const common::Rect& content, double cut,
                                             std::vector<SkeletonWarning>& warnings,
                                             const SkeletonThresholds& thresholds) {
    std::vector<common::Rect> boxes;
    if (gray.empty()) {
        return boxes;
    }
    // TAB-only（无五线行）暂不支持小节切分：不猜 TAB 带边界，也不在这里静默；
    // 根因 warning 由 api 层 system_plan 带 page/system 记录。
    if (system.staff_lines.empty()) {
        return boxes;
    }
    const int x0 = std::max(0, std::min(content.x, gray.width));
    const int x1 = std::max(x0, std::min(content.x1(), gray.width));
    if (x1 - x0 < 4) {
        warnings.push_back({"no_barlines", "content band too small", std::nullopt});
        return boxes;
    }
    // 被 thin 过滤删掉、但 coverage/core 已过的 ≥2px staff run（如对比度/缩放让真末小节线右缘
    // 只剩 2 列深墨）：只作右缘补线候选，不参与普通选带/分格。1px run 不入候选（见 helper）。
    std::vector<Run> staff_thin_right_candidates;
    const std::vector<Run> staff_runs =
        split_staff_band_runs(gray, system, x0, x1, cut, thresholds, &staff_thin_right_candidates);
    const TabBandRuns tab = split_tab_band_runs(gray, system, x0, x1, cut, thresholds);
    bool using_tab = false;
    std::vector<Run> runs = split_select_bar_runs(staff_runs, tab.runs, tab.trusted, x0, x1,
                                                  system.deg, thresholds, using_tab);
    // 右缘终止小节线可能只画在某一带（视频里 TAB 带或五线带都出现过缺失）。
    // 所选带没到达右缘时，从另一带补一条贴右缘的竖线，避免把最后一个真小节并进前一格。
    // 右缘基准取系统自身竖线证据的右端（staff/tab 两带 run 的 max(last)），不是整页内容框
    // 右端：页面右留白/噪声白边不再扩大 edge_take 的判定窗口。两带都没有 run 时才退回整页右端
    // （此时 runs.size()<2，原样返回，不新增框）。不做 unit 特判；阈值仍只用现有 edge_*_deg。
    // 右缘证据同时纳入“仅被 thin 过滤删掉、coverage/core 已过的 ≥2px staff run”（如真末线右缘
    // 只剩 2 列深墨），否则这类真末线既不在 staff_runs 里、又不会成为 other 候选，末格仍会丢。
    int anchor = -1;
    for (const Run& run : staff_runs) {
        anchor = std::max(anchor, run.last);
    }
    for (const Run& run : staff_thin_right_candidates) {
        anchor = std::max(anchor, run.last);
    }
    for (const Run& run : tab.runs) {
        anchor = std::max(anchor, run.last);
    }
    const int right_edge = anchor >= x0 ? anchor : x1;
    std::vector<Run> right_edge_candidates = using_tab ? staff_runs : tab.runs;
    right_edge_candidates.insert(right_edge_candidates.end(), staff_thin_right_candidates.begin(),
                                 staff_thin_right_candidates.end());
    split_extend_runs_to_right_edge(runs, right_edge_candidates, right_edge, system.deg,
                                    thresholds);
    if (runs.size() < 2) {
        warnings.push_back({"no_barlines", "fewer than two consistent barlines", std::nullopt});
        boxes.push_back(common::Rect{x0, system.top, x1 - x0, system.bottom - system.top});
        return boxes;
    }
    return split_build_measure_boxes(gray, system, content, runs, x0, x1, cut, thresholds,
                                     warnings);
}

} // namespace aiaomr::skeleton::detail
