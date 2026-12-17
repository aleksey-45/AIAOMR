#pragma once

// purify 测试公共辅助：定位仓库根 + 整页旋转/边缘填充（仅测试用，派生图写 build/tmp，
// 不改 assessment 原图）。

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "catch_amalgamated.hpp"

namespace aiaomr::purify::test_support {

// AIAOMR_TEST_FIXTURES_DIR = <repo>/src/purify/tests/fixtures；上溯 4 级是仓库根。
inline std::filesystem::path repo_root() {
    const std::filesystem::path fixtures = std::filesystem::path(AIAOMR_TEST_FIXTURES_DIR);
    return fixtures.parent_path().parent_path().parent_path().parent_path();
}

inline uint8_t border_median(const common::Image& image, int channel) {
    std::vector<uint8_t> samples;
    samples.reserve(static_cast<std::size_t>((image.width + image.height) * 2));
    for (int x = 0; x < image.width; ++x) {
        samples.push_back(image.pixel(x, 0)[channel]);
        samples.push_back(image.pixel(x, image.height - 1)[channel]);
    }
    for (int y = 0; y < image.height; ++y) {
        samples.push_back(image.pixel(0, y)[channel]);
        samples.push_back(image.pixel(image.width - 1, y)[channel]);
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
}

// 纯几何的双线性整页旋转（不扩边，边缘用原图 border 中位色填充；与 C3 transform.py 的
// ±2° 语义同向，插值核不同不影响倾斜方向/幅度）。样本来自 assessment 原图。
inline common::Image rotate_image(const common::Image& source, double angle_deg) {
    constexpr double kPi = 3.14159265358979323846;
    REQUIRE(source.channels == 3);
    common::Image out;
    out.width = source.width;
    out.height = source.height;
    out.channels = 3;
    out.pixels.assign(out.byte_size(), 255);
    uint8_t fill[3] = {border_median(source, 0), border_median(source, 1),
                       border_median(source, 2)};
    const double cx = (static_cast<double>(source.width) - 1.0) / 2.0;
    const double cy = (static_cast<double>(source.height) - 1.0) / 2.0;
    const double radians = angle_deg * kPi / 180.0;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    for (int y = 0; y < source.height; ++y) {
        for (int x = 0; x < source.width; ++x) {
            const double dx = static_cast<double>(x) - cx;
            const double dy = static_cast<double>(y) - cy;
            const double sx = cosine * dx + sine * dy + cx;
            const double sy = -sine * dx + cosine * dy + cy;
            const int x0 = static_cast<int>(std::floor(sx));
            const int y0 = static_cast<int>(std::floor(sy));
            uint8_t* destination = out.pixel(x, y);
            if (x0 < 0 || y0 < 0 || x0 >= source.width - 1 || y0 >= source.height - 1) {
                destination[0] = fill[0];
                destination[1] = fill[1];
                destination[2] = fill[2];
                continue;
            }
            const double fx = sx - static_cast<double>(x0);
            const double fy = sy - static_cast<double>(y0);
            const uint8_t* p00 = source.pixel(x0, y0);
            const uint8_t* p10 = source.pixel(x0 + 1, y0);
            const uint8_t* p01 = source.pixel(x0, y0 + 1);
            const uint8_t* p11 = source.pixel(x0 + 1, y0 + 1);
            for (int channel = 0; channel < 3; ++channel) {
                const double top = p00[channel] * (1.0 - fx) + p10[channel] * fx;
                const double bottom = p01[channel] * (1.0 - fx) + p11[channel] * fx;
                const double value = top * (1.0 - fy) + bottom * fy;
                destination[channel] =
                    static_cast<uint8_t>(std::clamp(std::lround(value), 0L, 255L));
            }
        }
    }
    return out;
}

} // namespace aiaomr::purify::test_support
