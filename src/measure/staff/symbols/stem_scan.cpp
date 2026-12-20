#include "stem_scan.hpp"

#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <opencv2/core.hpp>

// measure/staff：符干扫描。从符头旋转椭圆顶点出发，逐列追踪竖笔、左右扩成竖笔带；
// 只接受“几乎全墨、极细矩形”的带。所有阈值以五线间距 deg 为单位，来自
// StaffSymbolOptions::Stems；候选符头由调用方先完成。

namespace aiaomr::measure::detail::staff {
namespace {

constexpr double kPi = 3.14159265358979323846;

// deg → px，至少 1px（抗锯齿下限）；舍入位置沿用各调用点原式。
int deg_to_px(double value_deg, double deg) {
    return std::max(1, static_cast<int>(std::lround(value_deg * deg)));
}

struct ColumnInfo {
    int x{0};
    int end_y{0};
    double length{0};
    bool good{false};
};

// 收集窗口内每列的竖笔信息：贴头端不暗时沿反方向最多探 probe_max px 找同列暗点（符头边缘），
// 再沿 step 追踪竖笔（允许 ≤ gap_px 断口）。length = 起点到最远暗行；good = 实际覆墨率
// 达到 ink_coverage_min。
std::vector<ColumnInfo> scan_columns(const cv::Mat& binary, int x0, int x1, int start_y, int step,
                                     int probe_max, int gap_px, double ink_coverage_min) {
    std::vector<ColumnInfo> columns;
    columns.reserve(static_cast<std::size_t>(x1 - x0 + 1));
    for (int x = x0; x <= x1; ++x) {
        int local_start = start_y;
        if (!is_dark(binary, x, local_start)) {
            for (int offset = 1; offset <= probe_max; ++offset) {
                const int candidate = start_y - step * offset;
                if (candidate < 0 || candidate >= binary.rows) {
                    break;
                }
                if (is_dark(binary, x, candidate)) {
                    local_start = candidate;
                    break;
                }
            }
        }
        if (!is_dark(binary, x, local_start)) {
            columns.push_back(ColumnInfo{x, local_start, 0.0, false});
            continue;
        }
        int end_y = local_start;
        int dark = 0;
        int gap = 0;
        for (int y = local_start; y >= 0 && y < binary.rows; y += step) {
            if (is_dark(binary, x, y)) {
                gap = 0;
                end_y = y;
                ++dark;
            } else if (++gap > gap_px) {
                break;
            }
        }
        const int total = std::abs(end_y - local_start) + 1;
        const double coverage = static_cast<double>(dark) / static_cast<double>(total);
        columns.push_back(ColumnInfo{x, end_y, static_cast<double>(std::abs(end_y - local_start)),
                                     total > 0 && dark > 0 && coverage >= ink_coverage_min});
    }
    return columns;
}

// 候选 = 竖笔带：先找合格列（good 且长度达 length_min），按长度降序、x 升序逐一作核心，
// 再从核心向左右扩成同一条干（邻列 good、末端漂移 ≤ drift、长度差 ≤ 0.35*core+1）。
// 宽度、贴头距离、实际长度三闸不过则换下一核心；首个通过者即返回该侧候选。
StemCandidate find_band(const std::vector<ColumnInfo>& columns, const HeadVertex& vertex,
                        bool upward, double deg, const StaffSymbolOptions::Stems& options) {
    const int drift_px = deg_to_px(options.drift_max_deg, deg);
    const int attach_px = deg_to_px(options.attach_gap_deg, deg);
    const int width_max_px = deg_to_px(options.width_max_deg, deg);
    const double length_min = options.length_min_deg * deg;
    const int start_y = static_cast<int>(std::lround(vertex.y));
    std::vector<std::size_t> cores;
    cores.reserve(columns.size());
    for (std::size_t index = 0; index < columns.size(); ++index) {
        if (columns[index].good && columns[index].length >= length_min) {
            cores.push_back(index);
        }
    }
    std::sort(cores.begin(), cores.end(), [&columns](std::size_t left, std::size_t right) {
        return columns[left].length != columns[right].length
                   ? columns[left].length > columns[right].length
                   : columns[left].x < columns[right].x;
    });
    for (const std::size_t core : cores) {
        const ColumnInfo& core_column = columns[core];
        auto compatible = [&](std::size_t index) {
            const ColumnInfo& column = columns[index];
            if (!column.good || std::abs(column.end_y - core_column.end_y) > drift_px) {
                return false;
            }
            const double length_slack = 0.35 * core_column.length + 1.0;
            return std::abs(column.length - core_column.length) <= length_slack;
        };
        std::size_t left = core;
        std::size_t right = core;
        while (left > 0 && compatible(left - 1)) {
            --left;
        }
        while (right + 1 < columns.size() && compatible(right + 1)) {
            ++right;
        }
        const int width = columns[right].x - columns[left].x + 1;
        const double center =
            0.5 * (static_cast<double>(columns[left].x) + static_cast<double>(columns[right].x));
        // 贴头端必须是椭圆顶点，不是任意相邻竖线。
        if (width > width_max_px || std::abs(center - vertex.x) > attach_px) {
            continue;
        }
        int end_y = core_column.end_y;
        for (std::size_t index = left; index <= right; ++index) {
            end_y = upward ? std::min(end_y, columns[index].end_y)
                           : std::max(end_y, columns[index].end_y);
        }
        const double length = static_cast<double>(std::abs(end_y - start_y));
        if (length < length_min) {
            continue;
        }
        return StemCandidate{length,
                             center,
                             static_cast<double>(upward ? end_y : start_y),
                             static_cast<double>(upward ? start_y : end_y),
                             upward,
                             static_cast<double>(width)};
    }
    return {};
}

// 和弦共享符干：向上干的贴头端在最低音的右上顶点（干往上穿过所有头），
// 向下干的贴头端在最高音的左下顶点（干往下穿过所有头）；y 并列取组内先出现的头。
struct AttachPoint {
    const NoteHead* head{nullptr};
    HeadVertex vertex;
};

AttachPoint attachment_head(const std::vector<NoteHead>& heads, const std::vector<int>& members,
                            double deg, bool upward) {
    AttachPoint attach;
    for (const int member : members) {
        const NoteHead& head = heads[static_cast<std::size_t>(member)];
        const HeadVertex vertex = head_stem_vertex(head, deg, upward);
        if (attach.head == nullptr ||
            (upward ? vertex.y > attach.vertex.y : vertex.y < attach.vertex.y)) {
            attach = AttachPoint{&head, vertex};
        }
    }
    return attach;
}

// 单侧（上/下）搜索：收集列信息 → 找合格竖带 → 输出该侧候选。
StemCandidate best_side_candidate(const cv::Mat& binary, const std::vector<NoteHead>& heads,
                                  const std::vector<int>& members, int x0, int x1, bool upward,
                                  double deg, const StaffSymbolOptions::Stems& options) {
    if (x1 < x0 || members.empty()) {
        return {};
    }
    const AttachPoint attach = attachment_head(heads, members, deg, upward);
    const HeadVertex& vertex = attach.vertex;
    const int start_y = static_cast<int>(std::lround(vertex.y));
    if (vertex.y < 0.0 || vertex.y >= binary.rows || start_y < 0 || start_y >= binary.rows) {
        return {};
    }
    const int gap_px = deg_to_px(options.gap_deg, deg);
    const int step = upward ? -1 : 1;
    const int probe_max =
        std::max(2, static_cast<int>(std::lround(0.5 * attach.head->height_deg * deg)) + 2);
    const std::vector<ColumnInfo> columns =
        scan_columns(binary, x0, x1, start_y, step, probe_max, gap_px, options.ink_coverage_min);
    return find_band(columns, vertex, upward, deg, options);
}

// 上/下两侧择长；同长优先向上。两侧皆无候选时保持空候选（与原分支一致）。
StemCandidate select_better_side(const StemCandidate& up, const StemCandidate& down) {
    if (up.length > 0.0 || down.length > 0.0) {
        return up.length >= down.length ? up : down;
    }
    return {};
}

} // namespace

HeadVertex head_stem_vertex(const NoteHead& head, double deg, bool upward) {
    const double a = 0.5 * static_cast<double>(head.width_deg) * deg; // 半长轴（px）
    const double theta = static_cast<double>(head.angle_deg) * kPi / 180.0;
    const double sign = upward ? 1.0 : -1.0;
    return HeadVertex{static_cast<double>(head.cx) + sign * a * std::cos(theta),
                      static_cast<double>(head.cy) + sign * a * std::sin(theta)};
}

StemCandidate find_stem_for_group(const cv::Mat& binary, const std::vector<NoteHead>& heads,
                                  const std::vector<int>& members, double deg,
                                  const StaffSymbolOptions::Stems& options) {
    if (members.empty()) {
        return {};
    }
    const NoteHead& first = heads[static_cast<std::size_t>(members.front())];
    float group_left = static_cast<float>(first.box.x);
    float group_right = static_cast<float>(first.box.x1());
    for (const int member : members) {
        const NoteHead& head = heads[static_cast<std::size_t>(member)];
        group_left = std::min(group_left, static_cast<float>(head.box.x));
        group_right = std::max(group_right, static_cast<float>(head.box.x1()));
    }
    const double width = std::max(1.0, static_cast<double>(group_right - group_left));
    const int right_x0 =
        std::max(0, static_cast<int>(std::floor(group_left + options.x_right_min_ratio * width)));
    const int right_x1 = std::min(
        binary.cols - 1, static_cast<int>(std::ceil(group_right + options.x_right_max_deg * deg)));
    const int left_x0 =
        std::max(0, static_cast<int>(std::floor(group_left - options.x_right_max_deg * deg)));
    const int left_x1 =
        std::min(binary.cols - 1,
                 static_cast<int>(std::ceil(group_left + options.x_right_min_ratio * width)));
    const StemCandidate up =
        best_side_candidate(binary, heads, members, right_x0, right_x1, true, deg, options);
    const StemCandidate down =
        best_side_candidate(binary, heads, members, left_x0, left_x1, false, deg, options);
    return select_better_side(up, down);
}

} // namespace aiaomr::measure::detail::staff
