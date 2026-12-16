#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// UI 掩码只作无证据标记；拼页前把 UI 区域抹白，避免标题栏/播放器条参与 NCC 与拼接。
common::Image whiten_masked(const common::Image& image, const Mask& mask) {
    common::Image clean = image;
    if (mask.empty() || mask.width != image.width || mask.height != image.height) {
        return clean;
    }
    for (int y = 0; y < clean.height; ++y) {
        for (int x = 0; x < clean.width; ++x) {
            if (mask.at(x, y) == 0) {
                continue;
            }
            uint8_t* pixel = clean.pixel(x, y);
            for (int channel = 0; channel < clean.channels; ++channel) {
                pixel[channel] = 255;
            }
        }
    }
    return clean;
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
    const std::size_t total = static_cast<std::size_t>(image.width) * image.height;
    if (total == 0) {
        return 0;
    }
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = image.pixel(x, y);
            const int maxc = std::max({pixel[0], pixel[1], pixel[2]});
            const int minc = std::min({pixel[0], pixel[1], pixel[2]});
            ++chroma_histogram[static_cast<std::size_t>(maxc - minc)];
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
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            const int r = pixel[0];
            const int g = pixel[1];
            const int b = pixel[2];
            const int original_max = std::max({r, g, b});
            int maxc = original_max;
            int minc = std::min({r, g, b});
            if (noisy) {
                const uint8_t* smoothed_pixel =
                    smoothed.ptr<uint8_t>(y) + static_cast<std::size_t>(x) * 3;
                maxc = std::max({smoothed_pixel[0], smoothed_pixel[1], smoothed_pixel[2]});
                minc = std::min({smoothed_pixel[0], smoothed_pixel[1], smoothed_pixel[2]});
            }
            const int chroma = maxc - minc;
            if (chroma < min_chroma) {
                continue;
            }
            if (minc < kMinBright) {
                if (chroma < strong_chroma) {
                    continue;
                }
                pixel[0] = 255;
                pixel[1] = 255;
                pixel[2] = 255;
                ++wiped;
                continue;
            }
            pixel[0] = static_cast<uint8_t>(original_max);
            pixel[1] = static_cast<uint8_t>(original_max);
            pixel[2] = static_cast<uint8_t>(original_max);
            ++wiped;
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

UiProfile detect_ui_profile(const common::Image& image) {
    UiProfile profile;
    profile.row_ui.assign(static_cast<std::size_t>(image.height), 0);
    profile.pixel_ui.assign(static_cast<std::size_t>(image.width) * image.height, 0);
    int dark_rows = 0;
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
            ++dark_rows;
        }
    }
    (void)dark_rows;
    return profile;
}

} // namespace aiaomr::purify::detail
