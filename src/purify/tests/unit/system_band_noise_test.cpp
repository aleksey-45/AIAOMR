#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "../../stitch/system_internal.hpp"

namespace {

using aiaomr::purify::detail::FrameBands;
using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::match_row_bands;
using aiaomr::purify::detail::overlap_band_count;
using aiaomr::purify::detail::RowMatch;
using aiaomr::purify::detail::SystemBand;

void paint_block(GrayImage* image, int x, int y, int width, int height, uint8_t value) {
    for (int row = std::max(0, y); row < std::min(image->height, y + height); ++row) {
        for (int col = std::max(0, x); col < std::min(image->width, x + width); ++col) {
            image->pixels[image->index(col, row)] = value;
        }
    }
}

// 模仿真实视频帧的系统带缩略图：白纸 + 1px 谱线 + 稀疏音符/数字墨块（线外墨占比约 2%）。
// 线行在 NCC 里会被剔除，剩下的稀疏墨迹方差小，正是两帧独立噪声会把灰度相关压低的原因。
GrayImage make_sparse_band_sample(int variant) {
    GrayImage sample;
    sample.width = 160;
    sample.height = 200;
    sample.pixels.assign(static_cast<std::size_t>(sample.width) * sample.height, 255);
    const int staff_rows[] = {30, 44, 58, 72, 86};
    for (const int row : staff_rows) {
        paint_block(&sample, 20, row, 120, 1, 0);
    }
    const int tab_rows[] = {136, 152, 168, 184};
    for (const int row : tab_rows) {
        paint_block(&sample, 20, row, 120, 1, 0);
    }
    for (int note = 0; note < 5; ++note) {
        const int x = 22 + (note * 29 + variant * 23) % 104;
        const int y = 10 + (note * 11 + variant * 7) % 18;
        paint_block(&sample, x, y, 4, 5, 0);
    }
    for (int k = 0; k < 5; ++k) {
        const int x = 24 + (k * 23 + variant * 29) % 100;
        const int y = 40 + (k * 13 + variant * 13) % 36;
        paint_block(&sample, x, y, 4, 5, 0);
    }
    for (int digit = 0; digit < 5; ++digit) {
        const int x = 22 + (digit * 27 + variant * 19) % 104;
        const int y = 128 + (digit * 11 + variant * 11) % 56;
        paint_block(&sample, x, y, 3, 4, 0);
    }
    return sample;
}

uint32_t noise_hash(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

// 每个像素独立、均匀分布在 [-range, range]，方差约等于 sigma^2（σ15 时 range=26）。
GrayImage add_independent_noise(const GrayImage& clean, uint32_t seed, int sigma) {
    const int range = static_cast<int>(std::lround(std::sqrt(3.0) * sigma));
    GrayImage noisy = clean;
    for (int y = 0; y < noisy.height; ++y) {
        for (int x = 0; x < noisy.width; ++x) {
            const uint32_t value = seed ^ (static_cast<uint32_t>(y) * 0x9e3779b1u) ^
                                   (static_cast<uint32_t>(x) * 0x85ebca6bu);
            const int delta =
                static_cast<int>(noise_hash(value) % static_cast<uint32_t>(2 * range + 1)) - range;
            const int base = clean.at(x, y);
            noisy.pixels[noisy.index(x, y)] =
                static_cast<uint8_t>(std::clamp(base + delta, 0, 255));
        }
    }
    return noisy;
}

SystemBand make_band() {
    SystemBand band;
    band.y0 = 0;
    band.y1 = 200;
    band.staff_lines = 5;
    band.tab_lines = 4;
    band.first_line = 30;
    band.first_line_centers = {30, 44, 58, 72, 86};
    band.second_line_centers = {136, 152, 168, 184};
    return band;
}

} // namespace

TEST_CASE("match_row_bands: 独立噪声压低灰度相关时同一系统行仍匹配", "[purify][stitch][noise]") {
    const GrayImage clean = make_sparse_band_sample(0);
    const SystemBand band = make_band();
    // 同一行两份拷贝分别加独立噪声：σ8 与 σ15 都应判为同一行（旧实现 σ15 会跌破 0.93）。
    for (const int sigma : {8, 15}) {
        const GrayImage upper = add_independent_noise(clean, 0x1111u, sigma);
        const GrayImage lower = add_independent_noise(clean, 0x2222u, sigma);
        const RowMatch match = match_row_bands(upper, band, band.y0, lower, band, band.y0);
        INFO("sigma=" << sigma << " content=" << match.content << " number=" << match.number);
        CHECK(match.structure);
        CHECK(match.content >= 0.93);
        CHECK(match.matched);
    }
    // 内容不同的另一行即使同样加噪也不能靠平滑混成同一行。
    const GrayImage other = add_independent_noise(make_sparse_band_sample(1), 0x3333u, 15);
    const GrayImage noisy = add_independent_noise(clean, 0x1111u, 15);
    const RowMatch different = match_row_bands(noisy, band, band.y0, other, band, band.y0);
    CHECK(different.structure);
    CHECK_FALSE(different.matched);
}

TEST_CASE("overlap_band_count: 噪声帧的重叠系统带仍按同一行去重", "[purify][stitch][noise]") {
    const GrayImage clean = make_sparse_band_sample(0);
    const SystemBand band = make_band();
    FrameBands upper;
    upper.bands.push_back(band);
    upper.samples.push_back(add_independent_noise(clean, 0x4444u, 15));
    upper.sample_offsets.push_back(band.y0);
    upper.ok = true;
    FrameBands lower;
    lower.bands.push_back(band);
    lower.samples.push_back(add_independent_noise(clean, 0x5555u, 15));
    lower.sample_offsets.push_back(band.y0);
    lower.ok = true;
    // overlap=1 让相邻帧只追加未重叠的带；旧实现会因 content<0.93 返回 0 而多出一个系统。
    CHECK(overlap_band_count(upper, lower) == 1);
}
