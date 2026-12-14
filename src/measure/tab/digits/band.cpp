#include "../tab_digits_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// TAB 数字块的弦带准备：弦距估计 + 裁片自身二值化 + 连通域。
// 不抹弦线：这些谱的弦线在数字处断开，数字是独立连通域（见 tab_digits.cpp 文件头）。

namespace aiaomr::measure::detail {
namespace {

constexpr int kMinGraySpan = 8;

} // namespace

double tab_spacing(const std::vector<float>& tab_lines) {
    // 弦距：TAB 相邻弦线的中位间距（px）。P 页 TAB 弦距约 1.4–1.5 倍五线谱 deg。
    // 少于 2 条线没有间距可估：直接返回 0，避免空 vector 下标或 size-1 下溢。
    if (tab_lines.size() < 2) {
        return 0.0;
    }
    std::vector<double> spacings;
    spacings.reserve(tab_lines.size() - 1);
    for (std::size_t index = 1; index < tab_lines.size(); ++index) {
        spacings.push_back(static_cast<double>(tab_lines[index]) -
                           static_cast<double>(tab_lines[index - 1]));
    }
    std::sort(spacings.begin(), spacings.end());
    const double spacing = spacings[spacings.size() / 2];
    return spacing <= 1.0 ? 0.0 : spacing;
}

const char* build_tab_band(const common::Image& image, const std::vector<float>& tab_lines,
                           double band_pad, TabBand& band) {
    const int width = image.width;
    const int height = image.height;
    const int band_top = std::max(
        0, static_cast<int>(std::lround(static_cast<double>(tab_lines.front()) - band_pad)));
    const int band_bottom = std::min(
        height,
        static_cast<int>(std::lround(static_cast<double>(tab_lines.back()) + band_pad)) + 1);
    if (band_bottom - band_top < 3) {
        return kReasonBandTooSmall;
    }

    // 裁片自身二值化：阈值取 (min+max)/2（裁片一定同时有纸色和墨色，中点切分自足）。
    int minimum = 255;
    int maximum = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int value = gray_of(image, x, y);
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
        }
    }
    if (maximum - minimum < kMinGraySpan) {
        return kReasonBlankCrop;
    }
    const int cut = (minimum + maximum) / 2;
    band.top = band_top;
    band.height = band_bottom - band_top;
    band.ink.assign(static_cast<std::size_t>(width) * band.height, 0);
    for (int y = 0; y < band.height; ++y) {
        for (int x = 0; x < width; ++x) {
            band.ink[static_cast<std::size_t>(y) * width + x] =
                gray_of(image, x, band_top + y) < cut ? 1 : 0;
        }
    }
    band.map = components_of(band.ink, width, band.height);
    return nullptr;
}

} // namespace aiaomr::measure::detail
