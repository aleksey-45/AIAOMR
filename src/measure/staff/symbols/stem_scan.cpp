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

// 符干起点 = 旋转椭圆沿长轴的顶点：向上干在“右上”顶点，向下干在“左下”顶点。
struct HeadVertex {
    double x{0};
    double y{0};
};

HeadVertex head_stem_vertex(const NoteHead& head, double deg, bool upward) {
    const double a = 0.5 * static_cast<double>(head.width_deg) * deg;   // 半长轴（px）
    const double theta = static_cast<double>(head.angle_deg) * kPi / 180.0;
    const double sign = upward ? 1.0 : -1.0;
    return HeadVertex{static_cast<double>(head.cx) + sign * a * std::cos(theta),
                      static_cast<double>(head.cy) + sign * a * std::sin(theta)};
}

// 逐行追踪符干：允许左右漂移 ≤ drift_max_deg（deg，相对 staff spacing）和极短断口（gap_deg），
// 同时统计“实际暗行 / 覆盖行数”，用于“几乎全墨、不能有空白”的覆盖闸。
// 单列竖笔信息：从贴头端 start_y 沿 step 方向连续走，记录结束行/墨量/内部空白。
struct ColumnStroke {
    int end_y{0};
    int dark{0};
    int total{0};
    int max_gap{0};
};

ColumnStroke column_stroke(const cv::Mat& binary, int x, int start_y, int step, int gap_px) {
    ColumnStroke stroke;
    stroke.end_y = start_y;
    if (!is_dark(binary, x, start_y)) {
        return stroke;
    }
    int y = start_y;
    int gap = 0;
    while (y >= 0 && y < binary.rows) {
        if (is_dark(binary, x, y)) {
            if (gap > 0) {
                stroke.max_gap = std::max(stroke.max_gap, gap);
            }
            gap = 0;
            stroke.end_y = y;
            ++stroke.dark;
        } else {
            ++gap;
            if (gap > gap_px) {
                break;
            }
        }
        y += step;
    }
    stroke.total = std::abs(stroke.end_y - start_y) + 1;
    return stroke;
}

struct ColumnInfo {
    int x{0};
    int end_y{0};
    double length{0};
    bool good{false};
};

struct BandCandidate {
    double length{0};
    double center{0};
    int left{0};
    int right{0};
    int y_top{0};
    int y_bottom{0};
    bool valid{false};
};

// 候选 = 竖笔带：先找合格列，再从较长列向左右扩成同一条干（长度相近、末端漂移 ≤ drift）。
BandCandidate find_band(const std::vector<ColumnInfo>& columns, const HeadVertex& vertex,
                        bool upward, double deg, const StaffSymbolOptions::Stems& options) {
    BandCandidate band;
    const int drift_px =
        std::max(1, static_cast<int>(std::lround(options.drift_max_deg * deg)));
    const int attach_px =
        std::max(1, static_cast<int>(std::lround(options.attach_gap_deg * deg)));
    const int width_max_px =
        std::max(1, static_cast<int>(std::lround(options.width_max_deg * deg)));
    std::vector<std::size_t> cores;
    cores.reserve(columns.size());
    for (std::size_t index = 0; index < columns.size(); ++index) {
        if (columns[index].good && columns[index].length >= options.length_min_deg * deg) {
            cores.push_back(index);
        }
    }
    std::sort(cores.begin(), cores.end(), [&columns](std::size_t left, std::size_t right) {
        if (columns[left].length != columns[right].length) {
            return columns[left].length > columns[right].length;
        }
        return columns[left].x < columns[right].x;
    });
    for (const std::size_t core : cores) {
        const ColumnInfo& core_column = columns[core];
        auto compatible = [&](std::size_t index) {
            const ColumnInfo& column = columns[index];
            if (!column.good) {
                return false;
            }
            if (std::abs(column.end_y - core_column.end_y) > drift_px) {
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
        if (width > width_max_px) {
            continue;
        }
        const double attach = std::abs(center - vertex.x);
        if (attach > attach_px) {
            continue;   // 贴头端必须是椭圆的顶点，不是任意相邻竖线
        }
        int end_y = columns[core].end_y;
        for (std::size_t index = left; index <= right; ++index) {
            end_y = upward ? std::min(end_y, columns[index].end_y)
                           : std::max(end_y, columns[index].end_y);
        }
        const int start_y = static_cast<int>(std::lround(vertex.y));
        const double length = static_cast<double>(std::abs(end_y - start_y));
        if (length < options.length_min_deg * deg) {
            continue;
        }
        // 极细矩形：长度 / 宽度比不足说明是横梁/宽块，不是符干。
        if (width > 0 && length < options.aspect_min * static_cast<double>(width)) {
            continue;
        }
        band.length = length;
        band.center = center;
        band.left = columns[left].x;
        band.right = columns[right].x;
        band.y_top = upward ? end_y : start_y;
        band.y_bottom = upward ? start_y : end_y;
        band.valid = true;
        return band;
    }
    return band;
}

// 单侧（上/下）搜索：候选是“竖笔带”（多列），起点取该侧椭圆顶点。
StemCandidate best_side_candidate(const cv::Mat& binary, const std::vector<NoteHead>& heads,
                                  const std::vector<int>& members, int x0, int x1, bool upward,
                                  double deg, const StaffSymbolOptions::Stems& options) {
    StemCandidate best;
    if (x1 < x0 || members.empty()) {
        return best;
    }
    // 和弦共享符干：向上干的贴头端在最低音的右上顶点（干往上穿过所有头），
    // 向下干的贴头端在最高音的左下顶点（干往下穿过所有头）。
    const NoteHead* attach_head = nullptr;
    HeadVertex vertex;
    for (const int member : members) {
        const NoteHead& head = heads[static_cast<std::size_t>(member)];
        const HeadVertex candidate = head_stem_vertex(head, deg, upward);
        if (attach_head == nullptr || (upward ? candidate.y > vertex.y : candidate.y < vertex.y)) {
            attach_head = &head;
            vertex = candidate;
        }
    }
    if (attach_head == nullptr || vertex.y < 0.0 || vertex.y >= binary.rows) {
        return best;
    }
    const int start_y = static_cast<int>(std::lround(vertex.y));
    if (start_y < 0 || start_y >= binary.rows) {
        return best;
    }
    // 断口容差按 deg 归一（相对 staff spacing；1px 抗锯齿下限）。
    const int gap_px = std::max(1, static_cast<int>(std::lround(options.gap_deg * deg)));
    const int step = upward ? -1 : 1;
    const int probe_max =
        std::max(2, static_cast<int>(std::lround(0.5 * attach_head->height_deg * deg)) + 2);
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
        const ColumnStroke stroke =
            column_stroke(binary, x, local_start, step, gap_px);
        ColumnInfo info;
        info.x = x;
        info.end_y = stroke.end_y;
        info.length = static_cast<double>(std::abs(stroke.end_y - local_start));
        info.good = stroke.total > 0 && stroke.dark > 0 &&
                    static_cast<double>(stroke.dark) / static_cast<double>(stroke.total) >=
                        options.ink_coverage_min &&
                    stroke.max_gap <= std::max(1, gap_px);
        columns.push_back(info);
    }
    const BandCandidate band = find_band(columns, vertex, upward, deg, options);
    if (!band.valid) {
        return best;
    }
    best = StemCandidate{band.length, band.center, static_cast<double>(band.y_top),
                         static_cast<double>(band.y_bottom), upward,
                         static_cast<double>(band.right - band.left + 1)};
    return best;
}

}  // namespace

StemCandidate find_stem_for_group(const cv::Mat& binary, const std::vector<NoteHead>& heads,
                                  const std::vector<int>& members, double deg,
                                  const StaffSymbolOptions::Stems& options) {
    StemCandidate best;
    if (members.empty()) {
        return best;
    }
    float group_left = static_cast<float>(heads[static_cast<std::size_t>(members.front())].box.x);
    float group_right =
        static_cast<float>(heads[static_cast<std::size_t>(members.front())].box.x1());
    for (int member : members) {
        const NoteHead& head = heads[static_cast<std::size_t>(member)];
        group_left = std::min(group_left, static_cast<float>(head.box.x));
        group_right = std::max(group_right, static_cast<float>(head.box.x1()));
    }
    const double width = std::max(1.0, static_cast<double>(group_right - group_left));
    const int right_x0 =
        std::max(0, static_cast<int>(std::floor(group_left + options.x_right_min_ratio * width)));
    const int right_x1 = std::min(
        binary.cols - 1,
        static_cast<int>(std::ceil(group_right + options.x_right_max_deg * deg)));
    const int left_x0 = std::max(
        0, static_cast<int>(std::floor(group_left - options.x_right_max_deg * deg)));
    const int left_x1 = std::min(
        binary.cols - 1,
        static_cast<int>(std::ceil(group_left + options.x_right_min_ratio * width)));
    // 向上符干在符头右上顶点；向下符干在符头左下顶点。
    const StemCandidate up = best_side_candidate(
        binary, heads, members, right_x0, right_x1, true, deg, options);
    const StemCandidate down = best_side_candidate(
        binary, heads, members, left_x0, left_x1, false, deg, options);
    if (up.length > 0.0 || down.length > 0.0) {
        best = up.length >= down.length ? up : down;
    }
    return best;
}

}  // namespace aiaomr::measure::detail::staff
