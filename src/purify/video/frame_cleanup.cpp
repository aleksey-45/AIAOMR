#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// UI 掩码只作无证据标记；拼页前把 UI 区域抹白，避免标题栏/播放器条参与 NCC 与拼接（就地改写）。
void whiten_masked(common::Image& image, const Mask& mask) {
    if (mask.empty() || mask.width != image.width || mask.height != image.height) {
        return;
    }
    for (int y = 0; y < image.height; ++y) {
        uint8_t* row = image.row(y);
        const uint8_t* mask_row = mask.bits.data() + mask.index(0, y);
        for (int x = 0; x < image.width; ++x) {
            if (mask_row[x] == 0) {
                continue;
            }
            uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            for (int channel = 0; channel < image.channels; ++channel) {
                pixel[channel] = 255;
            }
        }
    }
}

// 半透明彩色叠加（小节高亮、播放头）在灰度上接近纸白，通道差却很明显。
// 高亮是半透明的：直接涂白会连下面的谱线一起抹掉，所以去色（三通道取最大），
// 纸白回到 255、被压亮的谱线仍保留为浅灰线。播放头这类高饱和深色 UI 是不透明的，
// 去色后仍会留下暗灰竖线被小节切分当成小节线，必须直接涂白。
int wipe_tint_overlays(common::Image& image) {
    if (image.empty() || image.channels != 3) {
        return 0;
    }
    constexpr int kMinChroma = 8;     // max-min 通道差：低于它认为是灰/白
    constexpr int kMinBright = 120;   // 最小通道：低于它认为是墨迹
    constexpr int kStrongChroma = 60; // 深色高饱和：不透明彩色 UI（播放头/进度条）
    // 噪声自适应：干净页/截图的通道差 p25≈0；高斯噪声会让整页通道差整体抬升（σ8≈7、σ15≈12）。
    // 固定底盘会把噪声纸面整页判成“半透明高亮”去色/涂白（hanabi noise 实测 wipe ~2.7M–3.2M px）。
    // 干净页（p25<4）走原逐像素判据（输出不变）；噪声页改用 5×5 均值色的通道差判色：随机噪声
    // 在 5×5 内抵消（σ8 p25_s≈1、σ15≈3），大面积高亮/播放头的色偏保留；门仍按噪声底成比例抬高。
    constexpr std::size_t kMinNoiseSamplePixels = 4096; // 小图样本不足以估噪声底，沿用常数门
    std::array<int, 256> chroma_histogram{};
    // 非噪声页 min_chroma 恒为 kMinChroma：直方图一遍顺手记录 chroma>=kMinChroma 的像素偏移
    // （行主序，与逐像素扫描同序），第二遍只回访这些候选；噪声页判色看 5×5 均值色，不能按
    // 原像素 chroma 预筛，仍走整帧扫描。
    std::vector<std::size_t> tint_candidates;
    const std::size_t total = static_cast<std::size_t>(image.width) * image.height;
    if (total == 0) {
        return 0;
    }
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = image.pixel(x, y);
            const int maxc = std::max({pixel[0], pixel[1], pixel[2]});
            const int minc = std::min({pixel[0], pixel[1], pixel[2]});
            const int chroma = maxc - minc;
            ++chroma_histogram[static_cast<std::size_t>(chroma)];
            if (chroma >= kMinChroma) {
                tint_candidates.push_back(
                    static_cast<std::size_t>(image.pixel(x, y) - image.pixels.data()));
            }
        }
    }
    int noise_floor_chroma = 0;
    std::size_t accumulated = 0;
    if (total >= kMinNoiseSamplePixels) {
        for (int value = 0; value < 256; ++value) {
            accumulated +=
                static_cast<std::size_t>(chroma_histogram[static_cast<std::size_t>(value)]);
            if (accumulated * 4 >= total) {
                noise_floor_chroma = value;
                break;
            }
        }
    }
    bool noisy = noise_floor_chroma >= 4;
    int min_chroma = kMinChroma;
    int strong_chroma = kStrongChroma;
    cv::Mat smoothed;
    if (noisy) {
        const cv::Mat source(image.height, image.width, CV_8UC3, image.pixels.data());
        cv::blur(source, smoothed, cv::Size(5, 5));
        std::array<int, 256> smoothed_histogram{};
        for (int y = 0; y < smoothed.rows; ++y) {
            const uint8_t* row = smoothed.ptr<uint8_t>(y);
            for (int x = 0; x < smoothed.cols; ++x) {
                const uint8_t* pixel = row + static_cast<std::size_t>(x) * 3;
                const int maxc = std::max({pixel[0], pixel[1], pixel[2]});
                const int minc = std::min({pixel[0], pixel[1], pixel[2]});
                ++smoothed_histogram[static_cast<std::size_t>(maxc - minc)];
            }
        }
        std::size_t smoothed_accumulated = 0;
        int smoothed_floor = 0;
        for (int value = 0; value < 256; ++value) {
            smoothed_accumulated +=
                static_cast<std::size_t>(smoothed_histogram[static_cast<std::size_t>(value)]);
            if (smoothed_accumulated * 4 >= total) {
                smoothed_floor = value;
                break;
            }
        }
        min_chroma = std::min(255, std::max(kMinChroma, (9 * smoothed_floor + 1) / 2));
        strong_chroma = std::min(255, std::max(kStrongChroma, 2 * min_chroma));
    }
    int wiped = 0;
    const auto wipe_pixel = [&](uint8_t* pixel, const uint8_t* smoothed_pixel) {
        const int r = pixel[0];
        const int g = pixel[1];
        const int b = pixel[2];
        const int original_max = std::max({r, g, b});
        int maxc = original_max;
        int minc = std::min({r, g, b});
        if (noisy) {
            maxc = std::max({smoothed_pixel[0], smoothed_pixel[1], smoothed_pixel[2]});
            minc = std::min({smoothed_pixel[0], smoothed_pixel[1], smoothed_pixel[2]});
        }
        const int chroma = maxc - minc;
        if (chroma < min_chroma) {
            return;
        }
        if (minc < kMinBright) {
            if (chroma < strong_chroma) {
                return;
            }
            pixel[0] = 255;
            pixel[1] = 255;
            pixel[2] = 255;
            ++wiped;
            return;
        }
        pixel[0] = static_cast<uint8_t>(original_max);
        pixel[1] = static_cast<uint8_t>(original_max);
        pixel[2] = static_cast<uint8_t>(original_max);
        ++wiped;
    };
    if (noisy) {
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                wipe_pixel(image.pixel(x, y),
                           smoothed.ptr<uint8_t>(y) + static_cast<std::size_t>(x) * 3);
            }
        }
    } else {
        for (const std::size_t offset : tint_candidates) {
            wipe_pixel(image.pixels.data() + offset, nullptr);
        }
    }
    return wiped;
}

// 找非空白墨迹边界（行/列暗像素数 > 2），外扩 margin；全白返回空矩形。
common::Rect ink_bounds(const common::Image& image, int margin) {
    if (image.empty()) {
        return common::Rect{};
    }
    std::vector<int> row_ink(static_cast<std::size_t>(image.height), 0);
    std::vector<int> col_ink(static_cast<std::size_t>(image.width), 0);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            if (common::luma_rgb(pixel, image.channels) < 210) {
                ++row_ink[static_cast<std::size_t>(y)];
                ++col_ink[static_cast<std::size_t>(x)];
            }
        }
    }
    int top = -1;
    int bottom = -1;
    int left = -1;
    int right = -1;
    for (int y = 0; y < image.height; ++y) {
        if (row_ink[static_cast<std::size_t>(y)] > 2) {
            if (top < 0) {
                top = y;
            }
            bottom = y;
        }
    }
    for (int x = 0; x < image.width; ++x) {
        if (col_ink[static_cast<std::size_t>(x)] > 2) {
            if (left < 0) {
                left = x;
            }
            right = x;
        }
    }
    if (top < 0 || left < 0) {
        return common::Rect{};
    }
    top = std::max(0, top - margin);
    bottom = std::min(image.height - 1, bottom + margin);
    left = std::max(0, left - margin);
    right = std::min(image.width - 1, right + margin);
    return common::Rect{left, top, right - left + 1, bottom - top + 1};
}

// 视频截图常见顶部标题栏/底部播放器：整行暗比例 >0.5 的连续边带直接裁掉（不依赖 UI mask
// 是否漏检）。
common::Rect edge_ui_bounds(const common::Image& image) {
    if (image.empty()) {
        return common::Rect{};
    }
    const auto dark_fraction = [&image](int y) {
        int dark = 0;
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            if (common::luma_rgb(pixel, image.channels) < 70) {
                ++dark;
            }
        }
        return static_cast<double>(dark) / image.width;
    };
    int top = 0;
    const int top_limit = std::max(1, image.height / 7);
    while (top < top_limit && dark_fraction(top) > 0.30) {
        ++top;
    }
    int bottom = image.height;
    const int bottom_limit = image.height - image.height / 7;
    while (bottom > bottom_limit && dark_fraction(bottom - 1) > 0.30) {
        --bottom;
    }
    if (top >= bottom) {
        return common::Rect{};
    }
    return common::Rect{0, top, image.width, bottom - top};
}

// 去斜救回专用：剥掉与帧边界连通的实心暗色伪影（旋转外露边的深色填边、标题条、播放器底栏），
// 连同被暗块完全围住的封闭孔洞（黑条里的浅色标题字形，见下方 hole fill）。
// 倾斜帧里这些区域是斜的/楔形的，不满足内容框“整列 >50% 暗”的边带判据而残留在帧内；
// 转正后它们变成页面左/右缘的假墨迹，被小节切分当成内容（尾格/并格）并打乱 printed 号。
// 伪影是实心厚块：横/竖连续暗游程 >= 页长边 10%（2560x1600 页约等于旧 250px）；hanabi/da_shi
// 的 ±2° 帧实测填边/标题/底栏 442–738px（17–29% 长边），倾斜后的乐谱线/符干/小节线同行或
// 同列游程 <=~121px（<=4.7%）；0.7/1.4/2.0 缩放后两者同比例变化（C4 measured）。谱面墨迹
// 有时紧贴帧顶（page2 首行系统），所以只剥“与边界连通且含实心长游程”的连通域，不能把所有
// 触边暗区都当伪影。暗区取 luma<128（存量绝对门，C4 记 legacy），再沿 luma<220 的抗锯齿
// 渐变边外扩 2 px，避免浅色残边再次撑大内容框。
int strip_border_dark_artifacts(common::Image& image, Mask* mask) {
    if (image.empty()) {
        return 0;
    }
    const int width = image.width;
    const int height = image.height;
    const std::size_t total = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const auto luma_at = [&image](int x, int y) {
        return common::luma_rgb(image.pixel(x, y), image.channels);
    };
    std::vector<uint8_t> dark(total, 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            dark[static_cast<std::size_t>(y) * width + x] =
                luma_at(x, y) < 128 ? uint8_t{1} : uint8_t{0};
        }
    }
    constexpr double kSolidRunMinPageFraction = 0.10;
    const int solid_run_min = std::max(
        1, static_cast<int>(std::lround(kSolidRunMinPageFraction * std::max(width, height))));
    std::vector<uint8_t> solid(total, 0);
    for (int y = 0; y < height; ++y) {
        int run = 0;
        for (int x = 0; x <= width; ++x) {
            const bool is_dark = x < width && dark[static_cast<std::size_t>(y) * width + x] != 0;
            if (is_dark) {
                ++run;
                continue;
            }
            if (run >= solid_run_min) {
                for (int k = x - run; k < x; ++k) {
                    solid[static_cast<std::size_t>(y) * width + k] = 1;
                }
            }
            run = 0;
        }
    }
    for (int x = 0; x < width; ++x) {
        int run = 0;
        for (int y = 0; y <= height; ++y) {
            const bool is_dark = y < height && dark[static_cast<std::size_t>(y) * width + x] != 0;
            if (is_dark) {
                ++run;
                continue;
            }
            if (run >= solid_run_min) {
                for (int k = y - run; k < y; ++k) {
                    solid[static_cast<std::size_t>(k) * width + x] = 1;
                }
            }
            run = 0;
        }
    }
    std::vector<uint8_t> strip(total, 0);
    std::vector<uint8_t> visited(total, 0);
    std::vector<int> stack;
    std::vector<int> component;
    const auto push_dark = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return;
        }
        const std::size_t offset = static_cast<std::size_t>(y) * width + x;
        if (visited[offset] != 0 || dark[offset] == 0) {
            return;
        }
        visited[offset] = 1;
        stack.push_back(static_cast<int>(offset));
    };
    const auto flood_from = [&](int sx, int sy) {
        stack.clear();
        component.clear();
        push_dark(sx, sy);
        bool has_solid_run = false;
        while (!stack.empty()) {
            const int offset = stack.back();
            stack.pop_back();
            component.push_back(offset);
            if (solid[static_cast<std::size_t>(offset)] != 0) {
                has_solid_run = true;
            }
            const int x = offset % width;
            const int y = offset / width;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx != 0 || dy != 0) {
                        push_dark(x + dx, y + dy);
                    }
                }
            }
        }
        if (has_solid_run) {
            for (const int offset : component) {
                strip[static_cast<std::size_t>(offset)] = 1;
            }
        }
    };
    for (int x = 0; x < width; ++x) {
        flood_from(x, 0);
        flood_from(x, height - 1);
    }
    for (int y = 0; y < height; ++y) {
        flood_from(0, y);
        flood_from(width - 1, y);
    }
    // 黑条/黑楔里可能嵌着浅色字形（视频标题条是白字黑底）：暗连通域只围住字形、并不包含
    // 字形像素，整体剥暗后字形残影会留在转正后的页面上被当成内容（顶部假墨迹）。这里把
    // “被 strip 完全围住的非 strip 像素”一并剥掉：从图像边界对非 strip 像素做 4 连通填充，
    // 到不了的即封闭孔洞。页面内容与纸面经白边/边界可达，不会被误填；未触边墨块/空心
    // 符头也不在 strip 内，不受影响。
    {
        std::vector<uint8_t> reached(total, 0);
        std::vector<int> free_stack;
        const auto push_free = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= width || y >= height) {
                return;
            }
            const std::size_t offset = static_cast<std::size_t>(y) * width + x;
            if (reached[offset] != 0 || strip[offset] != 0) {
                return;
            }
            reached[offset] = 1;
            free_stack.push_back(static_cast<int>(offset));
        };
        for (int x = 0; x < width; ++x) {
            push_free(x, 0);
            push_free(x, height - 1);
        }
        for (int y = 0; y < height; ++y) {
            push_free(0, y);
            push_free(width - 1, y);
        }
        while (!free_stack.empty()) {
            const int offset = free_stack.back();
            free_stack.pop_back();
            const int x = offset % width;
            const int y = offset / width;
            push_free(x - 1, y);
            push_free(x + 1, y);
            push_free(x, y - 1);
            push_free(x, y + 1);
        }
        for (std::size_t offset = 0; offset < total; ++offset) {
            if (strip[offset] == 0 && reached[offset] == 0) {
                strip[offset] = 1;
            }
        }
    }
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<int> grown;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t offset = static_cast<std::size_t>(y) * width + x;
                if (strip[offset] != 0 || luma_at(x, y) >= 220) {
                    continue;
                }
                bool touches = false;
                for (int dy = -1; dy <= 1 && !touches; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) {
                            continue;
                        }
                        const int nx = x + dx;
                        const int ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                            continue;
                        }
                        if (strip[static_cast<std::size_t>(ny) * width + nx] != 0) {
                            touches = true;
                            break;
                        }
                    }
                }
                if (touches) {
                    grown.push_back(static_cast<int>(offset));
                }
            }
        }
        if (grown.empty()) {
            break;
        }
        for (const int offset : grown) {
            strip[static_cast<std::size_t>(offset)] = 1;
        }
    }
    int whitened = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (strip[static_cast<std::size_t>(y) * width + x] == 0) {
                continue;
            }
            uint8_t* pixel = image.pixel(x, y);
            for (int channel = 0; channel < image.channels; ++channel) {
                pixel[channel] = 255;
            }
            if (mask != nullptr && !mask->empty() && mask->width == width &&
                mask->height == height) {
                mask->bits[mask->index(x, y)] = 1;
            }
            ++whitened;
        }
    }
    return whitened;
}

UiProfile detect_ui_profile(const common::Image& image) {
    UiProfile profile;
    profile.row_ui.assign(static_cast<std::size_t>(image.height), 0);
    profile.pixel_ui.assign(static_cast<std::size_t>(image.width) * image.height, 0);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        long sum = 0;
        int dark = 0;
        int colored = 0;
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            const int red = pixel[0];
            const int green = image.channels >= 3 ? pixel[1] : red;
            const int blue = image.channels >= 3 ? pixel[2] : red;
            const int maxc = std::max({red, green, blue});
            const int minc = std::min({red, green, blue});
            const int luminance = common::luma_rgb(pixel, image.channels);
            sum += luminance;
            if (luminance < 90) {
                ++dark;
            }
            if (maxc - minc > 40) {
                ++colored;
                profile.pixel_ui[static_cast<std::size_t>(y) * image.width + x] = 1;
            }
        }
        const double mean = static_cast<double>(sum) / std::max(1, image.width);
        const double dark_fraction = static_cast<double>(dark) / std::max(1, image.width);
        // 整行暗均值 + 高暗像素比例：标题/状态/播放器条；单条谱线行均值仍接近白。
        if (mean < 70.0 && dark_fraction > 0.5) {
            profile.row_ui[static_cast<std::size_t>(y)] = 1;
        }
    }
    return profile;
}

} // namespace aiaomr::purify::detail
