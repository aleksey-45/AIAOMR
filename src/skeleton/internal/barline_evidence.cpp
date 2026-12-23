#include "barline_evidence.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiaomr::skeleton::detail {
namespace {

constexpr double kRepeatDotRows[] = {1.5, 2.5}; // 圆点行位：相对带顶的 deg。

} // namespace

std::vector<Run> scan_bar_runs(const Gray& gray, const BarScanSpec& spec) {
    std::vector<Run> runs;
    const int left = std::clamp(spec.x0, 0, gray.width);
    const int right = std::clamp(spec.x1, 0, gray.width);
    const int top = std::clamp(spec.y0, 0, gray.height);
    const int bottom = std::clamp(spec.y1, 0, gray.height);
    if (right <= left || bottom <= top) {
        return runs;
    }
    const double rows = static_cast<double>(bottom - top);
    const double core_cut = spec.cut * spec.core_ratio;
    // 256 桶查表把逐像素的 cut/core_cut 比较和分支换成一次查表 + 位计数；`!(value >= cut)`
    // 保留 NaN cut 时“全暗”的原语义。bit0=暗，bit1=深墨。
    std::array<uint8_t, 256> flags{};
    for (int value = 0; value < 256; ++value) {
        const double numeric = static_cast<double>(value);
        const bool dark = !(numeric >= spec.cut);
        const bool core = dark && spec.core_ratio > 0.0 && numeric < core_cut;
        flags[static_cast<std::size_t>(value)] =
            static_cast<uint8_t>((dark ? 1 : 0) | (core ? 2 : 0));
    }
    auto append_column = [&](int x, int dark, int core) {
        const double coverage = static_cast<double>(dark) / rows;
        if (spec.coverage_inclusive ? coverage < spec.coverage : coverage <= spec.coverage) {
            return;
        }
        if (spec.core_ratio > 0.0 && static_cast<double>(core) / rows < 0.5) {
            return;
        }
        if (!runs.empty() && x - runs.back().last <= spec.column_gap) {
            runs.back().last = x;
        } else {
            runs.push_back(Run{x, x});
        }
    };
    // 行主序按 8 列分块：沿行带连续读像素、暗/深墨计数留在寄存器；比按列跨行读缓存更友好，
    // 计数与旧按列实现逐位一致（纯整数累加，coverage/core 判定与合并顺序不变）。
    const int kBlock = 8;
    for (int block_x = left; block_x < right; block_x += kBlock) {
        const int count = std::min(kBlock, right - block_x);
        if (count == kBlock) {
            int dark[kBlock] = {};
            int core[kBlock] = {};
            for (int y = top; y < bottom; ++y) {
                const uint8_t* row =
                    gray.pixels.data() + static_cast<std::size_t>(y) * gray.width + block_x;
                for (int k = 0; k < kBlock; ++k) {
                    const uint8_t value = flags[row[k]];
                    dark[k] += value & 1;
                    core[k] += value >> 1;
                }
            }
            for (int k = 0; k < kBlock; ++k) {
                append_column(block_x + k, dark[k], core[k]);
            }
            continue;
        }
        for (int k = 0; k < count; ++k) {
            const int x = block_x + k;
            int dark = 0;
            int core = 0;
            for (int y = top; y < bottom; ++y) {
                const uint8_t value = flags[gray.at(x, y)];
                dark += value & 1;
                core += value >> 1;
            }
            append_column(x, dark, core);
        }
    }
    if (spec.thin_filter_min_width > 0 &&
        std::any_of(runs.begin(), runs.end(),
                    [&](const Run& run) { return run.width() >= spec.thin_filter_min_width; })) {
        runs.erase(std::remove_if(
                       runs.begin(), runs.end(),
                       [&](const Run& run) { return run.width() < spec.thin_filter_min_width; }),
                   runs.end());
    }
    return runs;
}

std::vector<Cluster> cluster_bar_runs(const std::vector<Run>& runs, double gap) {
    std::vector<Cluster> clusters;
    for (const Run& run : runs) {
        if (clusters.empty() || static_cast<double>(run.first - clusters.back().last()) > gap) {
            clusters.emplace_back();
        }
        clusters.back().runs.push_back(run);
    }
    return clusters;
}

int count_repeat_dots(const Gray& gray, double cut, double staff_top, double staff_bottom,
                      RepeatDotRowFrame row_frame, int x0, int x1, double deg,
                      const SkeletonThresholds& thresholds) {
    const int y0 = std::max(0, static_cast<int>(std::lround(staff_top)));
    const int y1 = std::min(gray.height, static_cast<int>(std::lround(staff_bottom)) + 1);
    const int left = std::max(0, x0);
    const int right = std::min(gray.width, x1);
    if (right - left < 2 || y1 - y0 < 4) {
        return 0;
    }
    const int width = right - left;
    const int height = y1 - y0;
    // 圆点窗很小（约 deg×2.4deg）；自写 8 邻域连通域计数避免每簇建 cv::Mat + OpenCV 调用，
    // 面积/外接框/行位统计口径与 connectedComponentsWithStats 相同（计数与标签顺序无关）。
    std::vector<uint8_t> ink(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            ink[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                static_cast<std::size_t>(x)] = gray.at(left + x, y0 + y) < cut ? 1 : 0;
        }
    }
    const bool page_rows = row_frame == RepeatDotRowFrame::kPageStaffTop;
    const double max_side = thresholds.common.repeat_dot_max_deg * deg;
    const double tolerance = thresholds.common.repeat_dot_row_tol_deg * deg;
    const double row_base = page_rows ? staff_top : 0.0;
    const int min_area =
        static_cast<int>(std::lround(thresholds.common.repeat_dot_min_area_deg2 * deg * deg));
    int dots = 0;
    std::vector<int> stack;
    for (int start = 0; start < width * height; ++start) {
        if (ink[static_cast<std::size_t>(start)] != 1) {
            continue;
        }
        ink[static_cast<std::size_t>(start)] = 2; // 已访问
        stack.clear();
        stack.push_back(start);
        int min_x = start % width;
        int max_x = min_x;
        int min_y = start / width;
        int max_y = min_y;
        int area = 0;
        while (!stack.empty()) {
            const int index = stack.back();
            stack.pop_back();
            ++area;
            const int x = index % width;
            const int y = index / width;
            min_x = std::min(min_x, x);
            max_x = std::max(max_x, x);
            min_y = std::min(min_y, y);
            max_y = std::max(max_y, y);
            for (int dy = -1; dy <= 1; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= height) {
                    continue;
                }
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    if ((dx == 0 && dy == 0) || nx < 0 || nx >= width) {
                        continue;
                    }
                    const int neighbor = ny * width + nx;
                    if (ink[static_cast<std::size_t>(neighbor)] != 1) {
                        continue;
                    }
                    ink[static_cast<std::size_t>(neighbor)] = 2;
                    stack.push_back(neighbor);
                }
            }
        }
        const int box_width = max_x - min_x + 1;
        const int box_height = max_y - min_y + 1;
        if (box_width > max_side || box_height > max_side || area < min_area) {
            continue;
        }
        const double center_y =
            (page_rows ? static_cast<double>(y0) : 0.0) + min_y + box_height / 2.0;
        for (const double row_deg : kRepeatDotRows) {
            if (std::abs(center_y - (row_base + row_deg * deg)) <= tolerance) {
                ++dots;
                break;
            }
        }
    }
    return dots;
}

} // namespace aiaomr::skeleton::detail
