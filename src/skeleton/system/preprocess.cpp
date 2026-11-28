#include "../internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aiaomr::skeleton::detail {

namespace {
constexpr int kChromaMax = 8;           // RGB max-min <= 它才算近中性（黑/白/灰）
constexpr int kBrightLuminance = 170;   // 彩色像素：亮 -> 纸，暗 -> 墨
}  // namespace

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
                const int luminance =
                    (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000;
                const int max_channel = std::max(pixel[0], std::max(pixel[1], pixel[2]));
                const int min_channel = std::min(pixel[0], std::min(pixel[1], pixel[2]));
                value = luminance;
                // 谱线/小节线必须是黑色（低亮度且近中性）。彩色 UI 叠色（黄高亮/青蓝播放线）
                // 色度明显偏高：亮色当纸、暗色当墨，避免彩色竖线被当成小节线。
                if (max_channel - min_channel > kChromaMax) {
                    value = luminance >= kBrightLuminance ? 255 : 0;
                }
            }
            gray.pixels[static_cast<std::size_t>(y) * image.width + x] =
                static_cast<uint8_t>(value);
        }
    }
    return gray;
}

common::Image crop_image(const common::Image& image, const common::Rect& rect) {
    return common::crop_region(image, rect);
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
    std::vector<double> row_coverage(static_cast<std::size_t>(height), 0.0);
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
            row_coverage[static_cast<std::size_t>(y)] = coverage;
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
        if (groups[i].size() <= 2) {
            const int center = static_cast<int>(centers[i] + 0.5);
            LineRun run;
            run.center = static_cast<float>(centers[i]);
            run.top = groups[i].front();
            run.bottom = groups[i].back();
            run.extent = last[static_cast<std::size_t>(center)] -
                         first[static_cast<std::size_t>(center)] + 1;
            runs.push_back(run);
            continue;
        }
        // 厚横带多半是横梁/黑块：它们把穿过其中的谱线行并成一个厚组，组中心会偏离真实谱线
        // 位置、破坏五线等间距，进而丢掉整行系统（gallery page2 第 23 小节）。只在厚组里保留
        // “几乎整行都是墨”的行（谱线/弦线 coverage≈1），横梁带（coverage≈0.6）丢弃。
        std::vector<int> kept;
        for (const int y : groups[i]) {
            if (row_coverage[static_cast<std::size_t>(y)] >= 0.85) {
                kept.push_back(y);
            }
        }
        std::size_t cursor = 0;
        while (cursor < kept.size()) {
            std::size_t end = cursor + 1;
            while (end < kept.size() && kept[end] - kept[end - 1] <= 2) {
                ++end;
            }
            const double center =
                (static_cast<double>(kept[cursor]) + static_cast<double>(kept[end - 1])) / 2.0;
            const int rounded = static_cast<int>(center + 0.5);
            LineRun run;
            run.center = static_cast<float>(center);
            run.top = kept[cursor];
            run.bottom = kept[end - 1];
            run.extent = last[static_cast<std::size_t>(rounded)] -
                         first[static_cast<std::size_t>(rounded)] + 1;
            runs.push_back(run);
            cursor = end;
        }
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

}  // namespace aiaomr::skeleton::detail
