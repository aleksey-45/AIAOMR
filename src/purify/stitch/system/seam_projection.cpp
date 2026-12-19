#include "../system_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "../../internal/image_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

// ---- P2.5 跨帧合并的行结构工具（系统带无重叠时用）----
constexpr double kDarkThreshold = 170.0;
// 线行是画面中最长的水平墨迹：要求其行墨迹达到该帧观测峰值的这一比例，而不是固定
// 占页宽比例或绝对像素。峰值在同一灰度口径下从整帧行投影取得，随缩放同比变化；
// 号行/符干等内容行远低于峰值，不会混入线行。
constexpr double kLineRowPeakFraction = 0.5;
// 行内容检测阈值比谱线阈值宽：视频高亮会把谱线压到 170–210 灰，只认 < 170 会漏线。
constexpr int kContentInkCut = 210;

// 行墨迹数（< cut）。
int row_ink_count(const uint8_t* row, int width, int cut) {
    int ink = 0;
    for (int x = 0; x < width; ++x) {
        ink += row[x] < cut ? 1 : 0;
    }
    return ink;
}

// 线行墨迹门：整帧最强行墨迹 × kLineRowPeakFraction，保留小图的最小计数保护。
int line_row_min_ink(const GrayImage& gray) {
    int peak = 0;
    for (int y = 0; y < gray.height; ++y) {
        const int ink = row_ink_count(gray.pixels.data() + gray.index(0, y), gray.width,
                                      static_cast<int>(kDarkThreshold));
        peak = std::max(peak, ink);
    }
    return std::max(8, static_cast<int>(std::lround(peak * kLineRowPeakFraction)));
}

} // namespace

std::vector<int> line_centers(const GrayImage& gray, int y0, int y1) {
    std::vector<int> centers;
    if (gray.empty()) {
        return centers;
    }
    const int begin = std::max(0, y0);
    const int end = std::min(y1, gray.height);
    const int min_pixels = line_row_min_ink(gray);
    std::vector<std::pair<int, int>> runs;
    for (int y = begin; y < end; ++y) {
        const int ink = row_ink_count(gray.pixels.data() + gray.index(0, y), gray.width,
                                      static_cast<int>(kDarkThreshold));
        if (ink < min_pixels) {
            continue;
        }
        if (runs.empty() || y > runs.back().second + 1) {
            runs.emplace_back(y, y);
        } else {
            runs.back().second = y;
        }
    }
    if (runs.empty()) {
        return centers;
    }
    // 线内小断口的容差由观察到的线行厚度导出：断口不大于典型线厚时仍视为同一根线。
    std::vector<int> thickness;
    thickness.reserve(runs.size());
    for (const auto& run : runs) {
        thickness.push_back(run.second - run.first + 1);
    }
    std::sort(thickness.begin(), thickness.end());
    const std::size_t middle = thickness.size() / 2;
    const int typical_thickness = thickness.size() % 2 == 1
                                      ? thickness[middle]
                                      : (thickness[middle - 1] + thickness[middle]) / 2;
    const int gap_tolerance = std::max(1, typical_thickness);
    std::vector<std::pair<int, int>> merged;
    for (const auto& run : runs) {
        if (!merged.empty() && run.first - merged.back().second - 1 <= gap_tolerance) {
            merged.back().second = run.second;
        } else {
            merged.push_back(run);
        }
    }
    centers.reserve(merged.size());
    for (const auto& run : merged) {
        centers.push_back((run.first + run.second) / 2);
    }
    return centers;
}

int find_content_top(const GrayImage& gray, int lo, int hi, double staff_spacing) {
    if (gray.empty() || hi <= lo) {
        return hi;
    }
    const int start = std::min(hi, gray.height);
    const int bound = std::max(0, lo);
    // 号行与首线之间允许留白，但不超过一档观测线距：这会跳过同一系统行内的号行间距，
    // 不会越过上一系统带底（bound）。进入内容块后，首个空行就是块顶。
    const int leading_blank_limit =
        std::max(1, static_cast<int>(std::lround(std::max(0.0, staff_spacing))));
    int top = start;
    bool in_content = false;
    int leading_blank = 0;
    for (int y = start - 1; y >= bound; --y) {
        const int ink =
            row_ink_count(gray.pixels.data() + gray.index(0, y), gray.width, kContentInkCut);
        if (ink >= 2) {
            in_content = true;
            leading_blank = 0;
            top = y;
        } else if (in_content || ++leading_blank >= leading_blank_limit) {
            break;
        }
    }
    return top;
}

int count_line_rows(const GrayImage& gray, int y0, int y1) {
    if (gray.empty()) {
        return 0;
    }
    const int begin = std::max(0, y0);
    const int end = std::min(y1, gray.height);
    const int min_pixels = line_row_min_ink(gray);
    int lines = 0;
    for (int y = begin; y < end; ++y) {
        int ink = 0;
        const uint8_t* row = gray.pixels.data() + gray.index(0, y);
        for (int x = 0; x < gray.width; ++x) {
            ink += row[x] < kDarkThreshold ? 1 : 0;
        }
        lines += ink >= min_pixels ? 1 : 0;
    }
    return lines;
}

} // namespace aiaomr::purify::detail
