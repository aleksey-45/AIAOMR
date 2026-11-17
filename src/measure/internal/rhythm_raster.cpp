#include "rhythm_raster.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiaomr::measure::detail::rhythm {
namespace {

// 3 通道 RGB 的亮度权重（整数近似，避免浮点抖动；结果取高 8 位）。
constexpr int kWeightR = 77;
constexpr int kWeightG = 150;
constexpr int kWeightB = 29;
constexpr int kWeightShift = 8;

}  // namespace

GrayImage to_gray(const common::Image& image) {
    GrayImage gray;
    if (image.empty()) {
        return gray;
    }
    gray.width = image.width;
    gray.height = image.height;
    gray.gray.resize(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height));
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            int value = 0;
            if (image.channels >= 3) {
                value = (pixel[0] * kWeightR + pixel[1] * kWeightG + pixel[2] * kWeightB) >>
                        kWeightShift;
            } else {
                value = pixel[0];
            }
            gray.gray[static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
                      static_cast<std::size_t>(x)] = static_cast<uint8_t>(value);
        }
    }
    return gray;
}

uint8_t otsu_cut(const GrayImage& gray) {
    if (gray.empty()) {
        return 128;
    }
    std::array<std::int64_t, 256> histogram{};
    for (const uint8_t value : gray.gray) {
        ++histogram[value];
    }
    const std::int64_t total = static_cast<std::int64_t>(gray.gray.size());
    std::int64_t sum = 0;
    for (int value = 0; value < 256; ++value) {
        sum += static_cast<std::int64_t>(value) * histogram[value];
    }
    std::int64_t sum_background = 0;
    std::int64_t weight_background = 0;
    double best_variance = -1.0;
    int best_cut = 128;
    for (int value = 0; value < 256; ++value) {
        weight_background += histogram[value];
        if (weight_background == 0) {
            continue;
        }
        const std::int64_t weight_foreground = total - weight_background;
        if (weight_foreground == 0) {
            break;
        }
        sum_background += static_cast<std::int64_t>(value) * histogram[value];
        const double mean_background =
            static_cast<double>(sum_background) / static_cast<double>(weight_background);
        const double mean_foreground =
            static_cast<double>(sum - sum_background) / static_cast<double>(weight_foreground);
        const double difference = mean_background - mean_foreground;
        const double variance = static_cast<double>(weight_background) *
                                static_cast<double>(weight_foreground) * difference * difference;
        if (variance > best_variance) {
            best_variance = variance;
            best_cut = value;
        }
    }
    // Otsu 给出的是"背景/前景分界"；低于等号一侧才算墨迹，所以阈值本身作为上限。
    return static_cast<uint8_t>(std::clamp(best_cut, 0, 254));
}

BinaryImage binarize(const GrayImage& gray, uint8_t cut) {
    BinaryImage binary;
    if (gray.empty()) {
        return binary;
    }
    binary.width = gray.width;
    binary.height = gray.height;
    binary.ink.resize(gray.gray.size());
    for (std::size_t index = 0; index < gray.gray.size(); ++index) {
        binary.ink[index] = gray.gray[index] <= cut ? 1 : 0;
    }
    return binary;
}

std::vector<Run> row_runs(const BinaryImage& binary, int y, int x_begin, int x_end) {
    std::vector<Run> runs;
    if (y < 0 || y >= binary.height) {
        return runs;
    }
    const int left = std::max(0, x_begin);
    const int right = std::min(binary.width, x_end);
    bool in_run = false;
    int run_start = 0;
    for (int x = left; x < right; ++x) {
        const bool ink = binary.at(x, y) != 0;
        if (ink && !in_run) {
            in_run = true;
            run_start = x;
        } else if (!ink && in_run) {
            in_run = false;
            runs.push_back(Run{run_start, x - 1});
        }
    }
    if (in_run) {
        runs.push_back(Run{run_start, right - 1});
    }
    return runs;
}

void erase_rows(BinaryImage& binary, int y0, int y1) {
    const int top = std::max(0, y0);
    const int bottom = std::min(binary.height, y1);
    for (int y = top; y < bottom; ++y) {
        std::fill(binary.ink.begin() + static_cast<std::ptrdiff_t>(y) * binary.width,
                  binary.ink.begin() + static_cast<std::ptrdiff_t>(y + 1) * binary.width,
                  static_cast<uint8_t>(0));
    }
}

bool Component::row_span(int y, int& left, int& right) const {
    if (y < y0 || y > y1 || empty()) {
        return false;
    }
    const auto* row = mask.data() + static_cast<std::size_t>(y - y0) * width();
    int first = -1;
    int last = -1;
    for (int column = 0; column < width(); ++column) {
        if (row[column] == 0) {
            continue;
        }
        if (first < 0) {
            first = column;
        }
        last = column;
    }
    if (first < 0) {
        return false;
    }
    left = x0 + first;
    right = x0 + last;
    return true;
}

double Component::fill() const {
    const int box_area = width() * height();
    if (box_area <= 0) {
        return 0.0;
    }
    return static_cast<double>(area) / static_cast<double>(box_area);
}

namespace {

std::vector<Component> components_in_region(const BinaryImage& binary, int x_begin, int x_end,
                                            int y_begin, int y_end) {
    std::vector<Component> components;
    const int left = std::max(0, x_begin);
    const int right = std::min(binary.width, x_end);
    const int top = std::max(0, y_begin);
    const int bottom = std::min(binary.height, y_end);
    if (right <= left || bottom <= top || binary.empty()) {
        return components;
    }
    const int region_width = right - left;
    const int region_height = bottom - top;
    std::vector<int32_t> labels(static_cast<std::size_t>(region_width) *
                                    static_cast<std::size_t>(region_height),
                                0);
    const auto label_at = [&](int x, int y) -> int32_t& {
        return labels[static_cast<std::size_t>(y - top) * static_cast<std::size_t>(region_width) +
                      static_cast<std::size_t>(x - left)];
    };
    int next_label = 0;
    std::vector<int> stack;
    std::vector<std::pair<int, int>> points;
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            if (binary.at(x, y) == 0 || label_at(x, y) != 0) {
                continue;
            }
            ++next_label;
            Component component;
            component.x0 = x;
            component.y0 = y;
            component.x1 = x;
            component.y1 = y;
            points.clear();
            stack.clear();
            stack.push_back(y * binary.width + x);
            label_at(x, y) = next_label;
            while (!stack.empty()) {
                const int packed = stack.back();
                stack.pop_back();
                const int py = packed / binary.width;
                const int px = packed % binary.width;
                points.emplace_back(px, py);
                component.x0 = std::min(component.x0, px);
                component.x1 = std::max(component.x1, px);
                component.y0 = std::min(component.y0, py);
                component.y1 = std::max(component.y1, py);
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) {
                            continue;
                        }
                        const int nx = px + dx;
                        const int ny = py + dy;
                        if (nx < left || nx >= right || ny < top || ny >= bottom) {
                            continue;
                        }
                        if (binary.at(nx, ny) == 0 || label_at(nx, ny) != 0) {
                            continue;
                        }
                        label_at(nx, ny) = next_label;
                        stack.push_back(ny * binary.width + nx);
                    }
                }
            }
            component.area = static_cast<int>(points.size());
            component.mask.assign(
                static_cast<std::size_t>(component.width()) *
                    static_cast<std::size_t>(component.height()),
                0);
            for (const auto& point : points) {
                component.mask[static_cast<std::size_t>(point.second - component.y0) *
                                   static_cast<std::size_t>(component.width()) +
                               static_cast<std::size_t>(point.first - component.x0)] = 1;
            }
            components.push_back(std::move(component));
        }
    }
    return components;
}

}  // namespace

std::vector<Component> connected_components(const BinaryImage& binary, const Band& band) {
    return components_in_region(binary, 0, binary.width, band.y0, band.y1);
}

std::vector<Component> connected_components_rect(const BinaryImage& binary, int x0, int y0,
                                                 int x1, int y1) {
    return components_in_region(binary, x0, x1, y0, y1);
}

double x_overlap_ratio(const Component& first, const Component& second) {
    const int left = std::max(first.x0, second.x0);
    const int right = std::min(first.x1, second.x1);
    const int overlap = right - left + 1;
    if (overlap <= 0) {
        return 0.0;
    }
    const int narrower = std::min(first.width(), second.width());
    if (narrower <= 0) {
        return 0.0;
    }
    return static_cast<double>(overlap) / static_cast<double>(narrower);
}

}  // namespace aiaomr::measure::detail::rhythm
