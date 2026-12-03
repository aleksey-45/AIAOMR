#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// 旧 Python 版 detection_gray：彩色像素（通道极差 > 40）不参与谱线/行检测，视为白底，
// 避免高亮/播放头/彩色按钮干扰线组检测。这里只用于 ROI 检测，不改输出像素。
GrayImage detection_gray(const common::Image& image) {
    GrayImage gray;
    gray.width = image.width;
    gray.height = image.height;
    gray.pixels.assign(static_cast<std::size_t>(image.width) * image.height, 255);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            const int red = pixel[0];
            const int green = image.channels >= 3 ? pixel[1] : red;
            const int blue = image.channels >= 3 ? pixel[2] : red;
            const int maxc = std::max({red, green, blue});
            const int minc = std::min({red, green, blue});
            if (maxc - minc > 40) {
                continue; // 彩色 UI/高亮：检测时当白底
            }
            const int luminance = (red * 299 + green * 587 + blue * 114) / 1000;
            if (luminance < 160) {
                gray.pixels[static_cast<std::size_t>(y) * image.width + x] =
                    static_cast<uint8_t>(luminance);
            }
        }
    }
    return gray;
}

// music ROI：用 detection-gray 的水平线组（staff 5 线组 / TAB 4-6 线组）找第一/最后音乐行 band；
// ROI = first_band_top - margin .. last_band_bottom + margin，margin 用线距（deg）比例。
// 检测不到线组、ROI 过小、或 ROI 外没有明显非音乐墨迹时返回空（调用方回退 content box）。
common::Rect detect_music_roi_impl(const common::Image& image, int* spacing_out,
                                   int* outside_ink_out) {
    if (spacing_out != nullptr) {
        *spacing_out = 0;
    }
    if (outside_ink_out != nullptr) {
        *outside_ink_out = 0;
    }
    if (image.empty() || image.width < 32 || image.height < 64) {
        return common::Rect{};
    }
    const GrayImage gray = detection_gray(image);
    std::vector<int> row_dark(static_cast<std::size_t>(image.height), 0);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = gray.pixels.data() + static_cast<std::size_t>(y) * gray.width;
        for (int x = 0; x < image.width; ++x) {
            row_dark[static_cast<std::size_t>(y)] += row[x] < 160 ? 1 : 0;
        }
    }
    struct LineRun {
        int top{0};
        int bottom{0};
        int center{0};
    };
    std::vector<LineRun> lines;
    const int max_run = std::max(6, image.height / 400);
    // 末行可能只有 1-3 个小节，谱线不足页宽的一半（hanabi 105-107 约 43%）。
    // 用整行 45% 判线会把这种短行排除在 ROI 外，整条系统被裁掉；线组仍要求
    // 4/5 根等距长线，正文/标题行不会成组，所以阈值可以放低。
    constexpr double kLineRowFraction = 0.15;
    int y = 0;
    while (y < image.height) {
        if (static_cast<double>(row_dark[static_cast<std::size_t>(y)]) / image.width <
            kLineRowFraction) {
            ++y;
            continue;
        }
        int end = y;
        while (end < image.height &&
               static_cast<double>(row_dark[static_cast<std::size_t>(end)]) / image.width >=
                   kLineRowFraction) {
            ++end;
        }
        if (end - y <= max_run) {
            lines.push_back(LineRun{y, end - 1, (y + end - 1) / 2});
        }
        y = end;
    }
    if (lines.size() < 4) {
        return common::Rect{};
    }
    int thickness_sum = 0;
    for (const LineRun& line : lines) {
        thickness_sum += line.bottom - line.top + 1;
    }
    const int thickness = std::max(1, thickness_sum / static_cast<int>(lines.size()));
    std::vector<int> accepted_spacings;
    int first_top = -1;
    int last_bottom = -1;
    for (std::size_t index = 0; index + 3 < lines.size(); ++index) {
        for (int count : {5, 6, 4}) {
            if (index + static_cast<std::size_t>(count) > lines.size()) {
                continue;
            }
            std::vector<int> gaps;
            for (int offset = 1; offset < count; ++offset) {
                gaps.push_back(lines[index + static_cast<std::size_t>(offset)].center -
                               lines[index + static_cast<std::size_t>(offset - 1)].center);
            }
            std::vector<int> sorted_gaps = gaps;
            std::sort(sorted_gaps.begin(), sorted_gaps.end());
            const int median_gap = sorted_gaps[sorted_gaps.size() / 2];
            if (median_gap < std::max(3 * thickness, 4) ||
                median_gap > std::max(8, image.height / 12)) {
                continue;
            }
            bool uniform = true;
            for (const int gap : gaps) {
                if (gap < median_gap * 3 / 4 || gap > median_gap * 5 / 4) {
                    uniform = false;
                    break;
                }
            }
            if (!uniform) {
                continue;
            }
            accepted_spacings.push_back(median_gap);
            const int top = lines[index].top;
            const int bottom = lines[index + static_cast<std::size_t>(count) - 1].bottom;
            if (first_top < 0 || top < first_top) {
                first_top = top;
            }
            if (bottom > last_bottom) {
                last_bottom = bottom;
            }
        }
    }
    if (first_top < 0 || accepted_spacings.empty()) {
        return common::Rect{};
    }
    std::sort(accepted_spacings.begin(), accepted_spacings.end());
    const int spacing = accepted_spacings[accepted_spacings.size() / 2];
    const int margin_top = std::max(2 * thickness, 2 * spacing);
    const int margin_bottom = std::max(2 * thickness, 3 * spacing / 2);
    const int top = std::max(0, first_top - margin_top);
    const int bottom = std::min(image.height, last_bottom + margin_bottom);
    if (bottom - top < image.height / 4) {
        return common::Rect{};
    }
    common::Rect roi{0, top, image.width, bottom - top};
    int outside_dark = 0;
    for (int row = 0; row < image.height; ++row) {
        if (row >= roi.y && row < roi.y1()) {
            continue;
        }
        outside_dark += row_dark[static_cast<std::size_t>(row)];
    }
    if (spacing_out != nullptr) {
        *spacing_out = spacing;
    }
    if (outside_ink_out != nullptr) {
        *outside_ink_out = outside_dark;
    }
    return roi;
}

} // namespace aiaomr::purify::detail
