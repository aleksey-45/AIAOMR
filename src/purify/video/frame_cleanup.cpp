#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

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
    const std::size_t total = static_cast<std::size_t>(image.width) * image.height;
    if (total == 0) {
        return 0;
    }
    // 非噪声页 min_chroma 恒为 kMinChroma：算 chroma 后扫一遍，SWAR 每 8 像素同时判
    // chroma>=kMinChroma（回填候选偏移）与 chroma<=3（累计低色差像素数）。噪声底 < 4 等价于
    // 低色差像素不足 25%，不必为“是否噪声页”再建 256 档直方图；噪声页才走 5×5 均值色判色。
    cv::Mat chroma;
    {
        const cv::Mat source(image.height, image.width, CV_8UC3, image.pixels.data());
        cv::Mat channels[3];
        cv::split(source, channels);
        cv::Mat max_channel;
        cv::max(channels[0], channels[1], max_channel);
        cv::max(max_channel, channels[2], max_channel);
        cv::Mat min_channel;
        cv::min(channels[0], channels[1], min_channel);
        cv::min(min_channel, channels[2], min_channel);
        cv::subtract(max_channel, min_channel, chroma);
    }
    std::vector<std::size_t> tint_candidates;
    tint_candidates.reserve(total / 16);
    constexpr std::uint64_t kHighBits = 0x8080808080808080ULL;
    constexpr std::uint64_t kValueBits = 0x7F7F7F7F7F7F7F7FULL;
    constexpr std::uint64_t kOnePerByte = 0x0101010101010101ULL;
    constexpr std::uint64_t kCandidateBias = kOnePerByte * (0x80 - kMinChroma);
    constexpr std::uint64_t kLowBias = kOnePerByte * (0x80 - 4);
    std::size_t low_count = 0;
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = chroma.ptr<uint8_t>(y);
        const std::size_t row_offset = static_cast<std::size_t>(y) * image.stride();
        int x = 0;
        for (; x + 8 <= image.width; x += 8) {
            std::uint64_t word;
            std::memcpy(&word, row + x, sizeof(word));
            // 逐字节加 0x80-门限（值域 0..0x7F，无跨字节进位），高位置位即 >= 门限；
            // 原值本身带高位（>=128）时直接由 high_bits 置位。再按字节高位把 0/1 求和。
            const std::uint64_t values = word & kValueBits;
            const std::uint64_t high_bits = word & kHighBits;
            const std::uint64_t candidates = ((values + kCandidateBias) | high_bits) & kHighBits;
            const std::uint64_t lows = ~((values + kLowBias) | high_bits) & kHighBits;
            if (candidates != 0) {
                for (int i = 0; i < 8; ++i) {
                    if (row[x + i] >= kMinChroma) {
                        tint_candidates.push_back(row_offset + static_cast<std::size_t>(x + i) * 3);
                    }
                }
            }
            low_count += static_cast<std::size_t>(((lows >> 7) * kOnePerByte) >> 56);
        }
        for (; x < image.width; ++x) {
            const int value = row[x];
            if (value >= kMinChroma) {
                tint_candidates.push_back(row_offset + static_cast<std::size_t>(x) * 3);
            } else if (value < 4) {
                ++low_count;
            }
        }
    }
    // 噪声底 < 4 ⇔ chroma<=3 的像素不足 25%（精确计数与原直方图累计判定等价：比较在
    // total/4 附近敏感时各档计数 < 2^24，float 直方图无舍入）；total < 4096 沿用常数门。
    const bool noisy = total >= kMinNoiseSamplePixels && low_count * 4 < total;
    if (noisy) {
        // 噪声页判色看 5×5 均值色，不能按原像素 chroma 预筛；丢掉这批候选。
        tint_candidates.clear();
    }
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
        // T18（颜色提前）：强彩暗像素（播放头/进度条）的抗锯齿边是 chroma 不够 strong 的 tint
        // 像素（da_shi p9 原帧 x=1713 RGB 153,162,185：chroma 32、minc 153）——旧规则把它
        // 去色成 (185,185,185) 灰竖线，skeleton 去掉 thin 宽度门后会把它当小节线。颜色证据
        // wipe 之后就没了，故这里先把与强彩像素 8 邻接的 tint 像素一并抹白（不去色）。
        const int width = image.width;
        const int height = image.height;
        std::vector<uint8_t> strong_dark(total, 0);
        for (const std::size_t offset : tint_candidates) {
            const uint8_t* pixel = image.pixels.data() + offset;
            const int minc = std::min({pixel[0], pixel[1], pixel[2]});
            const int chroma = std::max({pixel[0], pixel[1], pixel[2]}) - minc;
            if (minc < kMinBright && chroma >= strong_chroma) {
                strong_dark[offset / 3] = 1;
            }
        }
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t idx = static_cast<std::size_t>(y) * width + x;
                if (strong_dark[idx] != 0) {
                    continue;
                }
                const uint8_t* pixel = image.pixels.data() + idx * 3;
                const int minc = std::min({pixel[0], pixel[1], pixel[2]});
                const int chroma = std::max({pixel[0], pixel[1], pixel[2]}) - minc;
                if (chroma < min_chroma) {
                    continue;
                }
                bool adjacent = false;
                for (int dy = -1; dy <= 1 && !adjacent; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= height) {
                        continue;
                    }
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= width) {
                            continue;
                        }
                        if (strong_dark[static_cast<std::size_t>(ny) * width + nx] != 0) {
                            adjacent = true;
                            break;
                        }
                    }
                }
                if (adjacent) {
                    uint8_t* fringe = image.pixels.data() + idx * 3;
                    fringe[0] = 255;
                    fringe[1] = 255;
                    fringe[2] = 255;
                    ++wiped;
                }
            }
        }
        for (const std::size_t offset : tint_candidates) {
            wipe_pixel(image.pixels.data() + offset, nullptr);
        }
    }
    return wiped;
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
