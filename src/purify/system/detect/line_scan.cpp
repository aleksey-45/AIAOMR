#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../detect.hpp"

namespace aiaomr::purify::detail {

namespace {

std::vector<int> cluster_line_rows(const std::vector<int>& line_rows, int cluster_gap) {
    if (line_rows.size() < 4) {
        return {};
    }
    std::vector<int> centers;
    int cluster_begin = line_rows.front();
    int cluster_end = line_rows.front();
    for (std::size_t index = 1; index < line_rows.size(); ++index) {
        const int y = line_rows[index];
        if (y - cluster_end <= cluster_gap) {
            cluster_end = y;
        } else {
            centers.push_back((cluster_begin + cluster_end) / 2);
            cluster_begin = y;
            cluster_end = y;
        }
    }
    centers.push_back((cluster_begin + cluster_end) / 2);
    return centers;
}

std::vector<int> row_dark_counts(const GrayImage& gray, double dark_cut) {
    // 整数像素 (double)v < dark_cut 等价于 v < ceil(dark_cut)；用整数比较 + 行指针，
    // 避免逐像素的 double 转换与 y*width 下标重算（同一判定，便于向量化）。
    const int cut = static_cast<int>(std::ceil(dark_cut));
    std::vector<int> counts(static_cast<std::size_t>(gray.height), 0);
    for (int y = 0; y < gray.height; ++y) {
        const uint8_t* row = gray.pixels.data() + gray.index(0, y);
        int dark = 0;
        for (int x = 0; x < gray.width; ++x) {
            if (row[x] < cut) {
                ++dark;
            }
        }
        counts[static_cast<std::size_t>(y)] = dark;
    }
    return counts;
}

} // namespace

std::vector<int> detect_line_centers(const GrayImage& gray, const SystemDetectParams& params,
                                     double dark_cut) {
    if (gray.empty()) {
        return {};
    }
    const std::vector<int> counts = row_dark_counts(gray, dark_cut);
    const int min_pixels =
        std::max(8, static_cast<int>(std::lround(gray.width * params.line_pixel_fraction)));
    std::vector<int> line_rows;
    for (int y = 0; y < gray.height; ++y) {
        if (counts[static_cast<std::size_t>(y)] >= min_pixels) {
            line_rows.push_back(y);
        }
    }
    return cluster_line_rows(line_rows, params.line_cluster_gap);
}

std::vector<int> detect_line_centers_relative(const GrayImage& gray, double dark_cut,
                                              double min_fraction, double relative_fraction,
                                              int cluster_gap) {
    if (gray.empty()) {
        return {};
    }
    const std::vector<int> counts = row_dark_counts(gray, dark_cut);
    const int max_count = *std::max_element(counts.begin(), counts.end());
    const int min_pixels = std::max({8, static_cast<int>(std::lround(gray.width * min_fraction)),
                                     static_cast<int>(std::lround(max_count * relative_fraction))});
    std::vector<int> line_rows;
    for (int y = 0; y < gray.height; ++y) {
        if (counts[static_cast<std::size_t>(y)] >= min_pixels) {
            line_rows.push_back(y);
        }
    }
    return cluster_line_rows(line_rows, cluster_gap);
}

double adaptive_layout_cut(const GrayImage& gray, const SystemDetectParams& params) {
    if (gray.empty()) {
        return params.layout_ink_cut_max;
    }
    // 大片白底会让连续像素命中同一桶，单一计数器的读改写有串行依赖；分 8 路独立计数
    // 再合并，直方图内容完全相同（净化页像素数远小于 uint32 上限）。
    std::array<std::array<uint32_t, 256>, 8> lanes{};
    const std::vector<uint8_t>& pixels = gray.pixels;
    const std::size_t pixel_count = pixels.size();
    std::size_t index = 0;
    for (; index + lanes.size() <= pixel_count; index += lanes.size()) {
        for (std::size_t lane = 0; lane < lanes.size(); ++lane) {
            ++lanes[lane][pixels[index + lane]];
        }
    }
    for (; index < pixel_count; ++index) {
        ++lanes[0][pixels[index]];
    }
    std::array<std::size_t, 256> histogram{};
    for (int value = 0; value < 256; ++value) {
        for (const auto& lane : lanes) {
            histogram[static_cast<std::size_t>(value)] += lane[static_cast<std::size_t>(value)];
        }
    }
    const auto target = static_cast<std::size_t>(static_cast<double>(gray.pixels.size()) *
                                                 params.layout_ink_percentile);
    std::size_t accumulated = 0;
    int percentile_value = 255;
    for (int value = 0; value < 256; ++value) {
        accumulated += histogram[static_cast<std::size_t>(value)];
        if (accumulated >= target) {
            percentile_value = value;
            break;
        }
    }
    return std::clamp(static_cast<double>(percentile_value) - params.layout_ink_cut_offset,
                      params.layout_ink_cut_min, params.layout_ink_cut_max);
}

} // namespace aiaomr::purify::detail
