#include "internal.hpp"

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
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* row = image.row(y);
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * image.channels;
            int value = pixel[0];
            if (image.channels >= 3) {
                value = (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000;
            }
            gray.pixels[static_cast<std::size_t>(y) * image.width + x] =
                static_cast<uint8_t>(std::clamp(value, 0, 255));
        }
    }
    return gray;
}

common::Image crop_image(const common::Image& image, const common::Rect& rect) {
    common::Image out;
    const int x0 = std::clamp(rect.x, 0, image.width);
    const int y0 = std::clamp(rect.y, 0, image.height);
    const int x1 = std::clamp(rect.x1(), 0, image.width);
    const int y1 = std::clamp(rect.y1(), 0, image.height);
    if (x1 <= x0 || y1 <= y0) {
        return out;
    }
    out.width = x1 - x0;
    out.height = y1 - y0;
    out.channels = image.channels;
    out.pixels.resize(out.byte_size());
    for (int y = 0; y < out.height; ++y) {
        const uint8_t* source = image.row(y0 + y) + static_cast<std::size_t>(x0) * image.channels;
        std::copy(source, source + out.stride(), out.row(y));
    }
    return out;
}

double adaptive_cut(const Gray& gray) {
    if (gray.empty()) {
        return 128.0;
    }
    std::array<std::size_t, 256> histogram{};
    for (const uint8_t value : gray.pixels) {
        ++histogram[value];
    }
    const std::size_t target = static_cast<std::size_t>(gray.pixels.size() * 0.8);
    std::size_t accumulated = 0;
    int p80 = 255;
    for (int value = 0; value < 256; ++value) {
        accumulated += histogram[value];
        if (accumulated >= target) {
            p80 = value;
            break;
        }
    }
    return std::max(60.0, std::min(200.0, static_cast<double>(p80) - 60.0));
}

std::vector<LineRun> line_runs(const Gray& gray, double cut) {
    std::vector<LineRun> runs;
    if (gray.empty()) {
        return runs;
    }
    const int width = gray.width;
    const int height = gray.height;
    std::vector<int> counts(static_cast<std::size_t>(height), 0);
    std::vector<int> first(static_cast<std::size_t>(height), width);
    std::vector<int> last(static_cast<std::size_t>(height), -1);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++counts[static_cast<std::size_t>(y)];
                first[static_cast<std::size_t>(y)] = std::min(first[static_cast<std::size_t>(y)], x);
                last[static_cast<std::size_t>(y)] = x;
            }
        }
    }
    const int min_extent = std::max(20, static_cast<int>(width * 0.10));
    std::vector<int> line_rows;
    for (int y = 0; y < height; ++y) {
        if (counts[static_cast<std::size_t>(y)] <= 0) {
            continue;
        }
        const int extent = last[static_cast<std::size_t>(y)] - first[static_cast<std::size_t>(y)] + 1;
        if (extent < min_extent) {
            continue;
        }
        const double coverage = static_cast<double>(counts[static_cast<std::size_t>(y)]) / extent;
        if (coverage > 0.60) {
            line_rows.push_back(y);
        }
    }
    if (line_rows.empty()) {
        return runs;
    }
    std::vector<std::vector<int>> groups;
    for (const int y : line_rows) {
        if (!groups.empty() && y - groups.back().back() <= 2) {
            groups.back().push_back(y);
        } else {
            groups.emplace_back(1, y);
        }
    }
    std::vector<double> centers;
    centers.reserve(groups.size());
    for (const auto& group : groups) {
        double sum = 0.0;
        for (const int y : group) {
            sum += y;
        }
        centers.push_back(sum / static_cast<double>(group.size()));
    }
    std::vector<double> gaps;
    for (std::size_t i = 1; i < centers.size(); ++i) {
        gaps.push_back(centers[i] - centers[i - 1]);
    }
    double limit = 6.0;
    if (!gaps.empty()) {
        std::sort(gaps.begin(), gaps.end());
        limit = std::max(6.0, static_cast<double>(std::lround(2.5 * gaps[gaps.size() / 4])));
    }
    for (std::size_t i = 0; i < centers.size(); ++i) {
        if (static_cast<double>(groups[i].size()) > limit) {
            continue;
        }
        const int center = static_cast<int>(centers[i] + 0.5);
        LineRun run;
        run.center = static_cast<float>(centers[i]);
        run.top = groups[i].front();
        run.bottom = groups[i].back();
        run.extent = last[static_cast<std::size_t>(center)] -
                     first[static_cast<std::size_t>(center)] + 1;
        runs.push_back(run);
    }
    return runs;
}

std::vector<int> ink_extents(const Gray& gray, double cut) {
    std::vector<int> extents;
    if (gray.empty()) {
        return extents;
    }
    const int width = gray.width;
    extents.resize(static_cast<std::size_t>(gray.height), 0);
    for (int y = 0; y < gray.height; ++y) {
        int first = width;
        int last = -1;
        for (int x = 0; x < width; ++x) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                first = std::min(first, x);
                last = x;
            }
        }
        if (last >= 0) {
            extents[static_cast<std::size_t>(y)] = last - first + 1;
        }
    }
    return extents;
}

int decoration_trim_px(const Gray& gray, double cut, const SystemCore& system, int edge_x,
                        int direction, double max_trim_deg) {
    if (gray.empty() || system.deg <= 0.0f) {
        return 0;
    }
    const double deg = system.deg;
    const int y0 = std::max(0, static_cast<int>(std::lround(system.staff_lines.front() - 0.5 * deg)));
    const int y1 = std::min(gray.height,
                            static_cast<int>(std::lround(system.tab_lines.back() + 0.5 * deg)) + 1);
    std::vector<int> line_rows;
    for (const float line_y : system.staff_lines) {
        line_rows.push_back(static_cast<int>(std::lround(line_y)));
    }
    for (const float line_y : system.tab_lines) {
        line_rows.push_back(static_cast<int>(std::lround(line_y)));
    }
    const auto is_line_row = [&line_rows](int y) {
        for (const int line : line_rows) {
            if (std::abs(y - line) <= 1) {
                return true;
            }
        }
        return false;
    };
    const int window = std::max(2, static_cast<int>(std::lround(max_trim_deg * deg)));
    const int gap = std::max(2, static_cast<int>(std::lround(0.25 * deg)));
    if (y1 <= y0 || window < gap) {
        return 0;
    }
    int last_ink = 0;  // 距边缘的墨迹列偏移（1 起）；0=窗口内无墨
    for (int offset = 1; offset <= window; ++offset) {
        const int x = edge_x + direction * offset;
        if (x < 0 || x >= gray.width) {
            break;
        }
        for (int y = y0; y < y1; ++y) {
            // 跳过五线/TAB 弦线那几行：横线穿过所有列，会把边界窗口全部算成"有墨"。
            if (is_line_row(y)) {
                continue;
            }
            if (static_cast<double>(gray.at(x, y)) < cut) {
                last_ink = offset;
                break;
            }
        }
    }
    if (last_ink == 0) {
        return 0;
    }
    // 只有当装饰墨迹之后仍有空白间隔（内容还在更里面）才裁；内容紧贴窗口末尾时不动，
    // 宁可不裁也不切到内容。
    if (last_ink + gap >= window) {
        return 0;
    }
    return last_ink + 2;  // 再多吃 2px，去掉线宽残边/抗锯齿
}

}  // namespace aiaomr::skeleton::detail
