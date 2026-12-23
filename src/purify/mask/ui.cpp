#include "ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "overlay.hpp"

namespace aiaomr::purify::detail {
namespace {

// UI 检测在缩略图上做；阈值按页面比例给出，避免固定 px 随分辨率失效。
constexpr int kAnalysisMaxSide = 1536;
constexpr double kDarkGray = 70.0;            // 视为暗像素的灰度上限
constexpr double kDarkRowFraction = 0.90;     // 整行长暗行
constexpr double kUniformStd = 8.0;           // 低方差（固定色/纯色块）
constexpr double kUniformDarkMean = 170.0;    // 固定深色块的平均灰度上限
constexpr double kColoredSpread = 30.0;       // RGB 通道均值差（彩色 UI 条）
constexpr double kColoredMean = 220.0;
constexpr double kEdgeBandFraction = 0.20;    // 播放器/页眉常驻区：上下 20%
constexpr double kEdgeDarkFraction = 0.55;
constexpr double kEdgeDarkMean = 130.0;
constexpr double kScrollbarEdgeFraction = 0.06;
constexpr double kScrollbarStd = 15.0;
constexpr double kScrollbarColorDelta = 25.0;
constexpr double kMinBandFraction = 0.004;    // 连续同类行/列的最小厚度
constexpr double kOvermaskGuard = 0.85;       // 覆盖超过该比例视为误检（深色整页）

struct RowStats {
    double mean{0.0};
    double stddev{0.0};
    double dark_fraction{0.0};
    double color_spread{0.0};
};

struct Band {
    int begin{0};
    int end{0};
};

std::vector<Band> collect_bands(const std::vector<uint8_t>& flags, int min_length) {
    std::vector<Band> bands;
    int begin = -1;
    for (int index = 0; index < static_cast<int>(flags.size()); ++index) {
        if (flags[static_cast<std::size_t>(index)] != 0) {
            if (begin < 0) {
                begin = index;
            }
        } else if (begin >= 0) {
            if (index - begin >= min_length) {
                bands.push_back(Band{begin, index});
            }
            begin = -1;
        }
    }
    if (begin >= 0 && static_cast<int>(flags.size()) - begin >= min_length) {
        bands.push_back(Band{begin, static_cast<int>(flags.size())});
    }
    return bands;
}

int scaled_begin(int value, double scale) {
    return static_cast<int>(std::floor(static_cast<double>(value) * scale));
}

int scaled_end(int value, double scale, int limit) {
    return std::min(limit, static_cast<int>(std::ceil(static_cast<double>(value) * scale)));
}

}  // namespace

UiMaskResult detect_ui_mask(const common::Image& image, bool build_mask) {
    UiMaskResult result;
    if (!common::validate_image(image)) {
        return result;
    }
    const common::Image small = downscale_rgb(image, kAnalysisMaxSide);
    const GrayImage gray = to_gray(small);
    if (gray.empty()) {
        return result;
    }
    const int width = gray.width;
    const int height = gray.height;

    // 行/列统计一遍行主序累计：灰度与 RGB 每像素只读一次；列累加仍按 y 递增，
    // 与原先逐列遍历的浮点累加顺序一致，结果逐位相同。
    struct ColumnStats {
        double sum{0.0};
        double sum_sq{0.0};
        double red{0.0};
        double green{0.0};
        double blue{0.0};
        int dark{0};
    };
    int histogram[256] = {};
    std::vector<uint8_t> row_flags(static_cast<std::size_t>(height), 0);
    std::vector<ColumnStats> columns(static_cast<std::size_t>(width));
    for (int y = 0; y < height; ++y) {
        double sum = 0.0;
        double sum_sq = 0.0;
        double red = 0.0;
        double green = 0.0;
        double blue = 0.0;
        int dark = 0;
        const uint8_t* gray_row = gray.pixels.data() + gray.index(0, y);
        const uint8_t* rgb_row = small.row(y);
        for (int x = 0; x < width; ++x) {
            const double value = gray_row[x];
            sum += value;
            sum_sq += value * value;
            if (value < kDarkGray) {
                ++dark;
            }
            const uint8_t* pixel = rgb_row + static_cast<std::size_t>(x) * 3;
            const int pixel_red = pixel[0];
            const int pixel_green = pixel[1];
            const int pixel_blue = pixel[2];
            red += pixel_red;
            green += pixel_green;
            blue += pixel_blue;
            ++histogram[gray_row[x]];
            ColumnStats& column = columns[static_cast<std::size_t>(x)];
            column.sum += value;
            column.sum_sq += value * value;
            if (value < kDarkGray) {
                ++column.dark;
            }
            column.red += pixel_red;
            column.green += pixel_green;
            column.blue += pixel_blue;
        }
        const double mean = sum / width;
        const double variance = std::max(0.0, sum_sq / width - mean * mean);
        RowStats stats;
        stats.mean = mean;
        stats.stddev = std::sqrt(variance);
        stats.dark_fraction = static_cast<double>(dark) / width;
        const double mean_red = red / width;
        const double mean_green = green / width;
        const double mean_blue = blue / width;
        stats.color_spread = std::max({mean_red, mean_green, mean_blue}) -
                             std::min({mean_red, mean_green, mean_blue});
        const double y_fraction = static_cast<double>(y) / height;
        const bool edge_row = y_fraction < kEdgeBandFraction ||
                              y_fraction >= 1.0 - kEdgeBandFraction;
        bool flag = false;
        if (stats.dark_fraction > kDarkRowFraction) {
            flag = true;
        } else if (stats.stddev < kUniformStd && stats.mean < kUniformDarkMean) {
            flag = true;
        } else if (stats.stddev < kUniformStd + 2.0 && stats.color_spread > kColoredSpread &&
                   stats.mean < kColoredMean) {
            flag = true;
        } else if (edge_row && stats.dark_fraction > kEdgeDarkFraction &&
                   stats.mean < kEdgeDarkMean) {
            flag = true;
        }
        row_flags[static_cast<std::size_t>(y)] = flag ? 1 : 0;
    }

    // 页面背景灰度（直方图中位数），用于滚动条“与纸色不同”的判断。
    int background = 0;
    std::size_t accumulated = 0;
    const std::size_t half = gray.pixels.size() / 2;
    for (int value = 0; value < 256; ++value) {
        accumulated += static_cast<std::size_t>(histogram[value]);
        if (accumulated > half) {
            background = value;
            break;
        }
    }

    const int min_band_rows =
        std::max(2, static_cast<int>(std::lround(height * kMinBandFraction)));
    std::vector<Band> row_bands = collect_bands(row_flags, min_band_rows);
    // 深色整页（暗色主题）会把所有行都判成 UI：此时宁可放弃行掩码也不整页遮住。
    std::size_t row_covered = 0;
    for (const Band& band : row_bands) {
        row_covered += static_cast<std::size_t>(band.end - band.begin);
    }
    if (static_cast<double>(row_covered) > 0.70 * height) {
        row_bands.clear();
    }

    std::vector<uint8_t> col_flags(static_cast<std::size_t>(width), 0);
    for (int x = 0; x < width; ++x) {
        const ColumnStats& column = columns[static_cast<std::size_t>(x)];
        const double mean = column.sum / height;
        const double variance = std::max(0.0, column.sum_sq / height - mean * mean);
        RowStats stats;
        stats.mean = mean;
        stats.stddev = std::sqrt(variance);
        stats.dark_fraction = static_cast<double>(column.dark) / height;
        stats.color_spread =
            std::max({column.red / height, column.green / height, column.blue / height}) -
            std::min({column.red / height, column.green / height, column.blue / height});
        const double x_fraction = static_cast<double>(x) / width;
        const bool near_edge = x_fraction < kScrollbarEdgeFraction ||
                               x_fraction >= 1.0 - kScrollbarEdgeFraction;
        bool flag = false;
        if (stats.dark_fraction > kDarkRowFraction) {
            flag = true;
        } else if (stats.stddev < kUniformStd && stats.mean < kUniformDarkMean) {
            flag = true;
        } else if (near_edge && stats.stddev < kScrollbarStd &&
                   std::fabs(stats.mean - background) > kScrollbarColorDelta) {
            flag = true;
        }
        col_flags[static_cast<std::size_t>(x)] = flag ? 1 : 0;
    }
    const int min_band_cols =
        std::max(2, static_cast<int>(std::lround(width * kMinBandFraction)));
    std::vector<Band> col_bands = collect_bands(col_flags, min_band_cols);
    std::size_t col_covered = 0;
    for (const Band& band : col_bands) {
        col_covered += static_cast<std::size_t>(band.end - band.begin);
    }
    if (static_cast<double>(col_covered) > 0.70 * width) {
        col_bands.clear();
    }

    // 先把行/列带映射回全帧坐标；行带之间、列带之间互不相交（collect_bands 至少隔一行，
    // 缩放 >= 1 只会让相邻带贴合），并集面积 = 行带面积 + 列带面积 - 行列交集面积。
    const double scale_x = static_cast<double>(image.width) / width;
    const double scale_y = static_cast<double>(image.height) / height;
    int row_height = 0;
    for (const Band& band : row_bands) {
        const int y0 = scaled_begin(band.begin, scale_y);
        const int y1 = scaled_end(band.end, scale_y, image.height);
        if (y0 < y1) {
            row_height += y1 - y0;
            result.rects.push_back(common::Rect{0, y0, image.width, y1 - y0});
        }
    }
    int col_width = 0;
    for (const Band& band : col_bands) {
        const int x0 = scaled_begin(band.begin, scale_x);
        const int x1 = scaled_end(band.end, scale_x, image.width);
        if (x0 < x1) {
            col_width += x1 - x0;
            result.rects.push_back(common::Rect{x0, 0, x1 - x0, image.height});
        }
    }
    const std::size_t total =
        static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height);
    const std::size_t marked = static_cast<std::size_t>(row_height) * image.width +
                               static_cast<std::size_t>(col_width) * image.height -
                               static_cast<std::size_t>(row_height) * col_width;
    result.coverage = static_cast<double>(marked) / static_cast<double>(total);
    if (result.coverage > kOvermaskGuard) {
        // 极可能把整页背景误判成 UI；放弃掩码，交给人眼 review。
        result.rects.clear();
        result.coverage = 0.0;
    } else if (!result.rects.empty()) {
        int left = image.width;
        int top = image.height;
        int right = 0;
        int bottom = 0;
        for (const common::Rect& rect : result.rects) {
            left = std::min(left, rect.x);
            top = std::min(top, rect.y);
            right = std::max(right, rect.x1());
            bottom = std::max(bottom, rect.y1());
        }
        result.bbox = common::Rect{left, top, right - left, bottom - top};
    }
    if (build_mask) {
        result.mask = make_mask(image.width, image.height);
        for (const common::Rect& rect : result.rects) {
            fill_mask_rect(result.mask, rect, 255);
        }
    }
    return result;
}

}  // namespace aiaomr::purify::detail
