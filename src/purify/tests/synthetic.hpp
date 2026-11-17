#pragma once

// purify 层内测试的合成图工具：直接构造 common::Image，避免引入外部图片 fixture。
// 测试离线、确定性，不写 tracked fixture。

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../deskew/rotate.hpp"
#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "../mask/overlay.hpp"

namespace aiaomr::purify::test {

inline int clamp_int(int value, int low, int high) {
    return std::min(std::max(value, low), high);
}

inline common::Image make_rgb(int width, int height, uint8_t red = 255, uint8_t green = 255,
                              uint8_t blue = 255) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
    for (int y = 0; y < height; ++y) {
        uint8_t* row = image.row(y);
        for (int x = 0; x < width; ++x) {
            row[x * 3] = red;
            row[x * 3 + 1] = green;
            row[x * 3 + 2] = blue;
        }
    }
    return image;
}

inline common::Image make_gray(int width, int height, uint8_t value = 255) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height),
                        value);
    return image;
}

inline void fill_rect(common::Image& image, common::Rect rect, uint8_t red, uint8_t green,
                      uint8_t blue) {
    const common::Rect clipped =
        common::intersect(rect, common::Rect{0, 0, image.width, image.height});
    if (clipped.empty()) {
        return;
    }
    for (int y = clipped.y; y < clipped.y1(); ++y) {
        uint8_t* row = image.row(y);
        for (int x = clipped.x; x < clipped.x1(); ++x) {
            row[static_cast<std::size_t>(x) * image.channels] = red;
            row[static_cast<std::size_t>(x) * image.channels + 1] = green;
            row[static_cast<std::size_t>(x) * image.channels + 2] = blue;
        }
    }
}

// 在指定区域画“乐谱”：横线 + 小节竖线；返回内容 bbox。
inline common::Rect draw_music(common::Image& image, int x0, int y0, int width, int height,
                               int line_gap = 12) {
    for (int y = y0; y < y0 + height; y += line_gap) {
        fill_rect(image, common::Rect{x0, y, width, 2}, 30, 30, 30);
    }
    const int bar_step = std::max(8, width / 8);
    for (int x = x0; x < x0 + width; x += bar_step) {
        fill_rect(image, common::Rect{x, y0, 2, height}, 30, 30, 30);
    }
    return common::Rect{x0, y0, width, height};
}

inline common::Image crop_copy(const common::Image& image, const common::Rect& rect) {
    return aiaomr::purify::detail::crop_image(image, rect);
}

// 单页乐谱图：白底 + 横线 + 小节竖线。
inline common::Image make_music_page(int width = 640, int height = 480) {
    auto image = make_rgb(width, height);
    draw_music(image, width / 8, height / 6, width - width / 4, height - height / 3, 10);
    return image;
}

// 高图：多个“系统”（横线 + 系统内小节竖线，位置随系统变化）夹空白间隔，
// 再叠唯一墨块；每个系统结构都不同，避免重合度估计被周期图案误导。
inline common::Image make_tall_page(int width = 300, int height = 400) {
    auto image = make_rgb(width, height);
    unsigned int seed = 20261113u;
    const auto next_random = [&seed]() {
        seed = (seed * 1103515245u + 12345u) & 0x7fffffffu;
        return seed;
    };
    int y = 8;
    while (y + 40 < height - 8) {
        const int line_gap = 8 + (y / 7) % 4;
        const int thickness = 1 + (y / 11) % 2;
        for (int line = 0; line < 4; ++line) {
            fill_rect(image, common::Rect{10, y + line * line_gap, width - 20, thickness}, 30, 30,
                      30);
        }
        const int bar_start = 14 + (y * 13) % 53;
        for (int x = bar_start; x < width - 14; x += 43 + ((x + y * 7) % 31)) {
            fill_rect(image, common::Rect{x, y, 2, 27}, 30, 30, 30);
        }
        const int note_x =
            12 + static_cast<int>(next_random() %
                                  static_cast<unsigned int>(std::max(1, width - 80)));
        fill_rect(image, common::Rect{note_x, y + 8, 7, 13}, 15, 15, 15);
        y += 4 * line_gap + 10 + static_cast<int>(next_random() % 18u);
    }
    return image;
}

inline common::Image rotate_copy(const common::Image& image, double degrees) {
    const auto rotated = aiaomr::purify::detail::rotate_to_level(image, degrees);
    return rotated.value();
}

inline std::size_t count_dark_pixels(const common::Image& image, const common::Rect& rect,
                                     int threshold = 128) {
    const common::Rect clipped =
        common::intersect(rect, common::Rect{0, 0, image.width, image.height});
    if (clipped.empty()) {
        return 0;
    }
    std::size_t dark = 0;
    for (int y = clipped.y; y < clipped.y1(); ++y) {
        const uint8_t* row = image.row(y);
        for (int x = clipped.x; x < clipped.x1(); ++x) {
            const int value = (row[static_cast<std::size_t>(x) * image.channels] * 299 +
                               row[static_cast<std::size_t>(x) * image.channels + 1] * 587 +
                               row[static_cast<std::size_t>(x) * image.channels + 2] * 114) /
                              1000;
            if (value < threshold) {
                ++dark;
            }
        }
    }
    return dark;
}

inline std::filesystem::path make_temp_dir(const std::string& name) {
    // 测试可能运行在受限沙箱里：写到进程当前目录（build 或 workspace）下，而不是系统 temp。
    std::error_code ignored;
    const std::filesystem::path base = std::filesystem::current_path() / "purify_test_tmp";
    std::filesystem::create_directories(base, ignored);
    const std::filesystem::path dir = base / name;
    std::filesystem::remove_all(dir, ignored);
    return dir;
}

inline std::vector<uint8_t> read_file_bytes(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(stream),
                                std::istreambuf_iterator<char>());
}

inline int label_index(const std::string& text, const std::string& prefix) {
    const std::size_t start = text.find(prefix);
    if (start == std::string::npos) {
        return -1;
    }
    return std::atoi(text.c_str() + start + prefix.size());
}

}  // namespace aiaomr::purify::test
