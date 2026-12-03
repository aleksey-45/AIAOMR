#include "../tab_digits_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// TAB 数字块的低层工具：灰度提取、8 连通域与掩码、弦线/矩形/排序辅助。
// 判据不在这里，见 band / candidates / blocks。

namespace aiaomr::measure::detail {

uint8_t gray_of(const common::Image& image, int x, int y) {
    const uint8_t* pixel = image.pixel(x, y);
    if (image.channels == 1) {
        return pixel[0];
    }
    // 3 通道：亮度用整数平均（裁片墨/纸是中性色，三通道近似相等；整数保证确定性）。
    return static_cast<uint8_t>(
        (static_cast<int>(pixel[0]) + static_cast<int>(pixel[1]) + static_cast<int>(pixel[2])) / 3);
}

ComponentMap components_of(const std::vector<uint8_t>& ink, int width, int height) {
    ComponentMap map;
    map.width = width;
    map.height = height;
    map.labels.assign(static_cast<std::size_t>(width) * height, -1);
    std::vector<int> stack;
    stack.reserve(4096);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t index = static_cast<std::size_t>(y) * width + x;
            if (ink[index] == 0 || map.labels[index] >= 0) {
                continue;
            }
            const int label = static_cast<int>(map.components.size());
            Component component;
            component.x = x;
            component.y = y;
            map.labels[index] = label;
            stack.clear();
            stack.push_back(static_cast<int>(index));
            while (!stack.empty()) {
                const int current = stack.back();
                stack.pop_back();
                const int cx = current % width;
                const int cy = current / width;
                ++component.area;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = cy + dy;
                    if (ny < 0 || ny >= height) {
                        continue;
                    }
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = cx + dx;
                        if (nx < 0 || nx >= width) {
                            continue;
                        }
                        const std::size_t next = static_cast<std::size_t>(ny) * width + nx;
                        if (ink[next] == 0 || map.labels[next] >= 0) {
                            continue;
                        }
                        map.labels[next] = label;
                        stack.push_back(static_cast<int>(next));
                    }
                }
            }
            map.components.push_back(component);
        }
    }
    // BFS 顺序不定，bbox 再扫一遍 label 图统一求。
    for (Component& component : map.components) {
        component.x = std::numeric_limits<int>::max();
        component.y = std::numeric_limits<int>::max();
        component.width = 0;
        component.height = 0;
        component.area = 0;
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int label = map.labels[static_cast<std::size_t>(y) * width + x];
            if (label < 0) {
                continue;
            }
            Component& component = map.components[static_cast<std::size_t>(label)];
            component.x = std::min(component.x, x);
            component.y = std::min(component.y, y);
            component.width = std::max(component.width, x + 1);
            component.height = std::max(component.height, y + 1);
            ++component.area;
        }
    }
    for (Component& component : map.components) {
        component.width -= component.x;
        component.height -= component.y;
    }
    return map;
}

std::vector<uint8_t> component_mask(const ComponentMap& map, int label, int x, int y, int width,
                                    int height) {
    std::vector<uint8_t> mask(static_cast<std::size_t>(width) * height, 0);
    for (int dy = 0; dy < height; ++dy) {
        for (int dx = 0; dx < width; ++dx) {
            const std::size_t index = static_cast<std::size_t>(y + dy) * map.width + x + dx;
            if (map.labels[index] == label) {
                mask[static_cast<std::size_t>(dy) * width + dx] = 1;
            }
        }
    }
    return mask;
}

int nearest_line(const std::vector<float>& tab_lines, double center_y, double max_distance) {
    int best = -1;
    double best_distance = 0.0;
    for (std::size_t index = 0; index < tab_lines.size(); ++index) {
        const double current = std::abs(static_cast<double>(tab_lines[index]) - center_y);
        if (best < 0 || current < best_distance) {
            best = static_cast<int>(index);
            best_distance = current;
        }
    }
    if (best < 0 || best_distance > max_distance) {
        return -1;
    }
    return best;
}

double median_int(std::vector<int> values) {
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle),
                     values.end());
    return static_cast<double>(values[middle]);
}

common::Rect union_rect(const common::Rect& left, const common::Rect& right) {
    const int x = std::min(left.x, right.x);
    const int y = std::min(left.y, right.y);
    const int x1 = std::max(left.x1(), right.x1());
    const int y1 = std::max(left.y1(), right.y1());
    return common::Rect{x, y, x1 - x, y1 - y};
}

int line_sort_key(const Candidate& candidate) {
    return candidate.line < 0 ? std::numeric_limits<int>::max() : candidate.line;
}

} // namespace aiaomr::measure::detail
