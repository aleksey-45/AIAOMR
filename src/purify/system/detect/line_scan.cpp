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

std::vector<int> detect_line_centers(const GrayImage& gray, const SystemDetectParams& params,
                                     double dark_cut) {
    if (gray.empty()) {
        return {};
    }
    std::vector<int> row_line_pixels(static_cast<std::size_t>(gray.height), 0);
    for (int y = 0; y < gray.height; ++y) {
        int line_pixels = 0;
        for (int x = 0; x < gray.width; ++x) {
            if (static_cast<double>(gray.at(x, y)) < dark_cut) {
                ++line_pixels;
            }
        }
        row_line_pixels[static_cast<std::size_t>(y)] = line_pixels;
    }
    const int min_pixels =
        std::max(8, static_cast<int>(std::lround(gray.width * params.line_pixel_fraction)));
    std::vector<int> line_rows;
    for (int y = 0; y < gray.height; ++y) {
        if (row_line_pixels[static_cast<std::size_t>(y)] >= min_pixels) {
            line_rows.push_back(y);
        }
    }
    if (line_rows.size() < 4) {
        return {};
    }

    std::vector<int> centers;
    int cluster_begin = line_rows.front();
    int cluster_end = line_rows.front();
    for (std::size_t index = 1; index < line_rows.size(); ++index) {
        const int y = line_rows[index];
        if (y - cluster_end <= params.line_cluster_gap) {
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

double adaptive_layout_cut(const GrayImage& gray, const SystemDetectParams& params) {
    if (gray.empty()) {
        return params.layout_ink_cut_max;
    }
    std::array<std::size_t, 256> histogram{};
    for (const uint8_t value : gray.pixels) {
        ++histogram[value];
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
