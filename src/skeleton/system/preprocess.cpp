#include "../internal/image.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aiaomr::skeleton::detail {

Gray to_gray(const common::Image& image) {
    Gray gray;
    if (image.empty()) {
        return gray;
    }
    gray.width = image.width;
    gray.height = image.height;
    gray.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
    common::gray_pixels(image, gray.pixels.data());
    return gray;
}

common::Image crop_image(const common::Image& image, const common::Rect& rect) {
    return common::crop_region(image, rect);
}

// 纸底亮度按粗网格估计（每格取 p90 当纸底），网格亮度极差小于该值视为“纸底均匀”，
// 整页不动：P 扫描页/干净 V 页因此逐字节不变。
namespace {
constexpr int kFlattenTilePx = 64;
constexpr int kFlattenMinSpread = 8;
// 归一化目标纸底与放大上限：过暗的格子（整格都是墨）不允许被放大成白纸。
constexpr int kFlattenTargetPaper = 250;
constexpr int kFlattenMinPaper = 180;

// 页像素数在受支持图像尺寸内 < 2^32；32 位计数让 tile/页直方图都落在 L1，并让
// 每像素只更新 tile 计数一次（页计数按 tile 汇总，不再每像素随机写页直方图）。
using Histogram = std::array<uint32_t, 256>;

// 直方图分位：target 取整口径与旧实现逐位一致（total=1 时 target=0，value=0 即命中）。
int histogram_percentile(const Histogram& histogram, std::size_t total, double fraction) {
    const std::size_t target = static_cast<std::size_t>(static_cast<double>(total) * fraction);
    std::size_t accumulated = 0;
    for (int value = 0; value < 256; ++value) {
        accumulated += histogram[static_cast<std::size_t>(value)];
        if (accumulated >= target) {
            return value;
        }
    }
    return 255;
}

Histogram page_histogram(const Gray& gray) {
    Histogram histogram{};
    for (const uint8_t value : gray.pixels) {
        ++histogram[value];
    }
    return histogram;
}

// p80 - 60 夹在 [60, 200]：页级阈值。
double cut_from_histogram(const Histogram& histogram, std::size_t total) {
    const int p80 = histogram_percentile(histogram, total, 0.8);
    return std::max(60.0, std::min(200.0, static_cast<double>(p80) - 60.0));
}

// 网格 p90 的平滑插值：先对网格做 3×3 中值，抑制“整格是墨”的假纸底，再双线性取样。
// 第一遍扫描同时累计全页直方图：纸底均匀、不改写像素时可直接据此求 cut。
std::vector<int> tile_paper_levels(const Gray& gray, int tile, int tiles_x, int tiles_y,
                                   Histogram& page) {
    // 只统计存储像素（整页=全页；系统条=本系统条），网格坐标相对存储首行。
    const int storage_w = gray.width;
    const int storage_h = gray.stored_height();
    std::vector<int> raw(static_cast<std::size_t>(tiles_x) * static_cast<std::size_t>(tiles_y),
                         255);
    for (int ty = 0; ty < tiles_y; ++ty) {
        for (int tx = 0; tx < tiles_x; ++tx) {
            const int x0 = tx * tile;
            const int y0 = ty * tile;
            const int x1 = std::min(storage_w, x0 + tile);
            const int y1 = std::min(storage_h, y0 + tile);
            Histogram histogram{};
            {
                // 纸底长 run（255）会让单直方图 ++hist[row[x]] 产生 store-forwarding 依赖链；
                // 4 路交错后合并，桶计数与逐像素累加完全相同（整数求和）。
                Histogram h0{};
                Histogram h1{};
                Histogram h2{};
                Histogram h3{};
                for (int y = y0; y < y1; ++y) {
                    const uint8_t* row =
                        gray.pixels.data() + static_cast<std::size_t>(y) * storage_w;
                    int x = x0;
                    for (; x + 3 < x1; x += 4) {
                        ++h0[row[x]];
                        ++h1[row[x + 1]];
                        ++h2[row[x + 2]];
                        ++h3[row[x + 3]];
                    }
                    for (; x < x1; ++x) {
                        ++h0[row[x]];
                    }
                }
                for (std::size_t value = 0; value < 256; ++value) {
                    histogram[value] = h0[value] + h1[value] + h2[value] + h3[value];
                }
            }
            const std::size_t total =
                static_cast<std::size_t>(x1 - x0) * static_cast<std::size_t>(y1 - y0);
            const int p90 = histogram_percentile(histogram, total, 0.9);
            for (int value = 0; value < 256; ++value) {
                page[static_cast<std::size_t>(value)] += histogram[static_cast<std::size_t>(value)];
            }
            raw[static_cast<std::size_t>(ty) * static_cast<std::size_t>(tiles_x) +
                static_cast<std::size_t>(tx)] = p90;
        }
    }
    std::vector<int> smoothed = raw;
    for (int ty = 0; ty < tiles_y; ++ty) {
        for (int tx = 0; tx < tiles_x; ++tx) {
            std::array<int, 9> window{};
            int count = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int ny = std::clamp(ty + dy, 0, tiles_y - 1);
                    const int nx = std::clamp(tx + dx, 0, tiles_x - 1);
                    window[static_cast<std::size_t>(count)] =
                        raw[static_cast<std::size_t>(ny) * static_cast<std::size_t>(tiles_x) +
                            static_cast<std::size_t>(nx)];
                    ++count;
                }
            }
            std::sort(window.begin(), window.begin() + count);
            smoothed[static_cast<std::size_t>(ty) * static_cast<std::size_t>(tiles_x) +
                     static_cast<std::size_t>(tx)] = window[static_cast<std::size_t>(count / 2)];
        }
    }
    return smoothed;
}

} // namespace

double flatten_and_adaptive_cut(Gray& gray) {
    if (gray.empty()) {
        return 128.0;
    }
    // 系统级 cut：只对存储的像素（系统条/整页）做光照归一化与直方图；网格按存储尺寸划分。
    const int storage_w = gray.width;
    const int storage_h = gray.stored_height();
    const int tiles_x = std::max(1, (storage_w + kFlattenTilePx - 1) / kFlattenTilePx);
    const int tiles_y = std::max(1, (storage_h + kFlattenTilePx - 1) / kFlattenTilePx);
    const std::size_t total = gray.pixels.size();
    if (tiles_x < 2 && tiles_y < 2) {
        return cut_from_histogram(page_histogram(gray), total);
    }
    Histogram page{};
    const std::vector<int> paper = tile_paper_levels(gray, kFlattenTilePx, tiles_x, tiles_y, page);
    const auto [low, high] = std::minmax_element(paper.begin(), paper.end());
    if (*high - *low < kFlattenMinSpread) {
        return cut_from_histogram(page, total); // 纸底本来均匀：不动像素
    }
    // 逐个网格双线性插值纸底，再按比例把纸底拉到 target：墨迹随之变浅但相对对比度不变。
    // 先把 x 方向的 tile 下标/权重、y 方向的 y0/y1/fy 预计算好，内层只做两次线性插值，
    // 避免每个像素都 floor/clamp/lambda。
    // 变换 pass 同时累计新像素的全局直方图，cut 直接用变换后的结果（不另做第三遍扫描）。
    const double tile_w = static_cast<double>(storage_w) / static_cast<double>(tiles_x);
    const double tile_h = static_cast<double>(storage_h) / static_cast<double>(tiles_y);
    std::vector<int> x0s(static_cast<std::size_t>(storage_w));
    std::vector<int> x1s(static_cast<std::size_t>(storage_w));
    std::vector<double> fxs(static_cast<std::size_t>(storage_w));
    for (int x = 0; x < storage_w; ++x) {
        const double gx = (static_cast<double>(x) + 0.5) / tile_w - 0.5;
        const int x0 = std::clamp(static_cast<int>(std::floor(gx)), 0, tiles_x - 1);
        x0s[static_cast<std::size_t>(x)] = x0;
        x1s[static_cast<std::size_t>(x)] = std::clamp(x0 + 1, 0, tiles_x - 1);
        fxs[static_cast<std::size_t>(x)] = std::clamp(gx - static_cast<double>(x0), 0.0, 1.0);
    }
    page.fill(0);
    for (int y = 0; y < storage_h; ++y) {
        const double gy = (static_cast<double>(y) + 0.5) / tile_h - 0.5;
        const int y0 = std::clamp(static_cast<int>(std::floor(gy)), 0, tiles_y - 1);
        const int y1 = std::clamp(y0 + 1, 0, tiles_y - 1);
        const double fy = std::clamp(gy - static_cast<double>(y0), 0.0, 1.0);
        const int* paper_top =
            paper.data() + static_cast<std::size_t>(y0) * static_cast<std::size_t>(tiles_x);
        const int* paper_bottom =
            paper.data() + static_cast<std::size_t>(y1) * static_cast<std::size_t>(tiles_x);
        uint8_t* pixels = gray.pixels.data() + static_cast<std::size_t>(y) * storage_w;
        for (int x = 0; x < storage_w; ++x) {
            const int x0 = x0s[static_cast<std::size_t>(x)];
            const int x1 = x1s[static_cast<std::size_t>(x)];
            const double fx = fxs[static_cast<std::size_t>(x)];
            const double top = static_cast<double>(paper_top[x0]) * (1.0 - fx) +
                               static_cast<double>(paper_top[x1]) * fx;
            const double bottom = static_cast<double>(paper_bottom[x0]) * (1.0 - fx) +
                                  static_cast<double>(paper_bottom[x1]) * fx;
            const double local_paper =
                std::max<double>(kFlattenMinPaper, top * (1.0 - fy) + bottom * fy);
            const double scale = static_cast<double>(kFlattenTargetPaper) / local_paper;
            const double value = static_cast<double>(pixels[x]) * scale;
            const uint8_t pixel = static_cast<uint8_t>(std::clamp(value, 0.0, 255.0));
            pixels[x] = pixel;
            ++page[pixel];
        }
    }
    return cut_from_histogram(page, total);
}

void flatten_illumination(Gray& gray) {
    (void)flatten_and_adaptive_cut(gray);
}

double adaptive_cut(const Gray& gray) {
    if (gray.empty()) {
        return 128.0;
    }
    return cut_from_histogram(page_histogram(gray), gray.pixels.size());
}

} // namespace aiaomr::skeleton::detail
