#include "../system_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "../../internal/image_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

// ---- P2.5 跨帧合并的行结构工具（系统带无重叠时用）----
constexpr double kDarkThreshold = 170.0;
constexpr double kLinePixelFraction = 0.35;
// 行内容检测阈值比谱线阈值宽：视频高亮会把谱线压到 170–210 灰，只认 < 170 会漏线。
constexpr int kContentInkCut = 210;
// 内容块起点扫描：连续这么多行无墨迹就认为进入了系统间空白。
constexpr int kContentBlankRun = 6;
// 线行聚类：同一根线内部允许的行距。
constexpr int kLineClusterGap = 3;

// 行墨迹数（< cut）。
int row_ink_count(const uint8_t* row, int width, int cut) {
    int ink = 0;
    for (int x = 0; x < width; ++x) {
        ink += row[x] < cut ? 1 : 0;
    }
    return ink;
}

} // namespace

std::vector<int> line_centers(const GrayImage& gray, int y0, int y1) {
    std::vector<int> centers;
    if (gray.empty()) {
        return centers;
    }
    const int begin = std::max(0, y0);
    const int end = std::min(y1, gray.height);
    const int min_pixels =
        std::max(8, static_cast<int>(std::lround(gray.width * kLinePixelFraction)));
    bool in_cluster = false;
    int cluster_begin = 0;
    int cluster_end = 0;
    for (int y = begin; y < end; ++y) {
        const int ink = row_ink_count(gray.pixels.data() + gray.index(0, y), gray.width,
                                      static_cast<int>(kDarkThreshold));
        const bool line_row = ink >= min_pixels;
        if (!line_row) {
            if (in_cluster) {
                centers.push_back((cluster_begin + cluster_end) / 2);
                in_cluster = false;
            }
            continue;
        }
        if (!in_cluster) {
            in_cluster = true;
            cluster_begin = y;
            cluster_end = y;
        } else if (y - cluster_end <= kLineClusterGap) {
            cluster_end = y;
        } else {
            centers.push_back((cluster_begin + cluster_end) / 2);
            cluster_begin = y;
            cluster_end = y;
        }
    }
    if (in_cluster) {
        centers.push_back((cluster_begin + cluster_end) / 2);
    }
    return centers;
}

int find_content_top(const GrayImage& gray, int lo, int hi) {
    if (gray.empty() || hi <= lo) {
        return hi;
    }
    const int start = std::min(hi, gray.height);
    const int bound = std::max(0, lo);
    int top = start;
    int blank_run = 0;
    for (int y = start - 1; y >= bound; --y) {
        const int ink =
            row_ink_count(gray.pixels.data() + gray.index(0, y), gray.width, kContentInkCut);
        if (ink >= 2) {
            blank_run = 0;
            top = y;
        } else if (++blank_run >= kContentBlankRun) {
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
    const int min_pixels =
        std::max(8, static_cast<int>(std::lround(gray.width * kLinePixelFraction)));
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
