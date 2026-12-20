#include "../rest_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

// 候选生成与结构特征：二值化、谱线行忽略、连通域、碎片合并、线位/锚/钩数。
// 不含类型判定；小矩形判定在 rest_decision.hpp，rests.cpp 只负责装配。

namespace aiaomr::measure::detail::rest {

// 谱线残留横条的高度上限（deg 倍数）：0.05·deg。实测 staff deg 20–30.5 → 1.0–1.5px（原生只认 1px
// 残条）；1.4× 缩放后 deg≈28–43 → 1.4–2.1px（覆盖 2px 残条）。残条不是扁平小字形（整/半休止，
// 高度 ≤deg）的一部分；并入高块（符头/符干/梁残片）保持原判。PX-1 由写死 1px 改为相对
// deg（kletka）。
// bbox 高度是整数行数：P 尺度归一化后的 deg 可到 19.3–19.5，0.05·deg<1px，若直接与整数高度
// 比较，最小 1 行残条永远不算残条（整休止被并高而失配）。故残条门在 mergeable 里取
// max(1.0, 0.05·deg)：1.0 只是“至少 1 行”的光栅量化机械底，不是可调判定阈值；deg≥20 时
// 0.05·deg≥1，与原值逐位相同。
constexpr double kLineResidueMaxHeightDeg = 0.05;

namespace {

// 只用谱表带的行做 Otsu：V 帧裁片里 TAB 区/灰底会把整图阈值抬高（hanabi cell 24 全休止被吞）。
int otsu_threshold_band(const cv::Mat& gray, int y0, int y1) {
    y0 = std::max(0, y0);
    y1 = std::min(gray.rows, y1);
    std::size_t histogram[256] = {0};
    for (int y = y0; y < y1; ++y) {
        const uint8_t* row = gray.ptr<uint8_t>(y);
        for (int x = 0; x < gray.cols; ++x) {
            ++histogram[row[x]];
        }
    }
    double total = 0.0;
    double sum_all = 0.0;
    for (int index = 0; index < 256; ++index) {
        total += static_cast<double>(histogram[index]);
        sum_all += static_cast<double>(index) * static_cast<double>(histogram[index]);
    }
    double weight_back = 0.0;
    double sum_back = 0.0;
    double best_variance = -1.0;
    int best = 0;
    for (int threshold = 0; threshold < 256; ++threshold) {
        weight_back += static_cast<double>(histogram[threshold]);
        if (weight_back <= 0.0 || weight_back >= total) {
            continue;
        }
        sum_back += static_cast<double>(threshold) * static_cast<double>(histogram[threshold]);
        const double mean_back = sum_back / weight_back;
        const double mean_fore = (sum_all - sum_back) / (total - weight_back);
        const double variance =
            weight_back * (total - weight_back) * (mean_back - mean_fore) * (mean_back - mean_fore);
        if (variance > best_variance) {
            best_variance = variance;
            best = threshold;
        }
    }
    return best + 1;
}

Component merge_two(const Component& a, const Component& b) {
    Component merged;
    // 连通域框宽高 >= 1，common::unite 与旧并集在可达输入上等价。
    merged.box = common::unite(a.box, b.box);
    merged.mask.assign(static_cast<std::size_t>(merged.box.width) * merged.box.height, 0);
    const auto blit = [&merged](const Component& part) {
        for (int y = 0; y < part.box.height; ++y) {
            for (int x = 0; x < part.box.width; ++x) {
                if (part.mask[static_cast<std::size_t>(y) * part.box.width + x] == 0) {
                    continue;
                }
                const int dx = part.box.x - merged.box.x + x;
                const int dy = part.box.y - merged.box.y + y;
                merged.mask[static_cast<std::size_t>(dy) * merged.box.width + dx] = 1;
            }
        }
    };
    blit(a);
    blit(b);
    merged.ink = 0;
    for (uint8_t value : merged.mask) {
        merged.ink += value != 0 ? 1 : 0;
    }
    return merged;
}

bool mergeable(const Component& a, const Component& b, double overlap_ratio, double gap_deg,
               double deg) {
    // 谱线残留横条（线心取整/厚线外沿）按线距相对化：高度 ≤ max(1 行, kLineResidueMaxHeightDeg·deg)
    // 才是残条（kletka scale_140 整休止被 1px 残条拉高 bbox、摊薄 fill 的失配即由此来；
    // deg=19.3–19.5 时 0.05·deg<1px，1.0 是 bbox 最小整数行数的机械底）。
    const double residue_max = std::max(1.0, kLineResidueMaxHeightDeg * deg);
    const bool a_residue = static_cast<double>(a.box.height) <= residue_max;
    const bool b_residue = static_cast<double>(b.box.height) <= residue_max;
    if (a_residue != b_residue) {
        const Component& other = a_residue ? b : a;
        if (static_cast<double>(other.box.height) <= deg) {
            return false;
        }
    }
    const int overlap = std::min(a.box.x1(), b.box.x1()) - std::max(a.box.x, b.box.x);
    const int min_width = std::min(a.box.width, b.box.width);
    if (min_width <= 0 || overlap < overlap_ratio * min_width) {
        return false;
    }
    const int gap = std::max(a.box.y, b.box.y) - std::min(a.box.y1(), b.box.y1()) - 1;
    return gap <= gap_deg * deg;
}

std::vector<Component> merge_fragments(std::vector<Component> components, double overlap_ratio,
                                       double gap_deg, double deg) {
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t i = 0; i < components.size() && !changed; ++i) {
            for (std::size_t j = i + 1; j < components.size(); ++j) {
                if (!mergeable(components[i], components[j], overlap_ratio, gap_deg, deg)) {
                    continue;
                }
                components[i] = merge_two(components[i], components[j]);
                components.erase(components.begin() + static_cast<std::ptrdiff_t>(j));
                changed = true;
                break;
            }
        }
    }
    return components;
}

int count_hook_bands(const Component& component, double protrude_deg, int row_gap_px, double deg) {
    // 单行残条在下面的 protrude 判据下本就产不出 band（limit ≤ 唯一行左缘），无需额外 px 守卫。
    if (component.ink == 0) {
        return 0;
    }
    std::vector<int> left_edge(static_cast<std::size_t>(component.box.height), -1);
    for (int y = 0; y < component.box.height; ++y) {
        for (int x = 0; x < component.box.width; ++x) {
            if (component.mask[static_cast<std::size_t>(y) * component.box.width + x] != 0) {
                left_edge[static_cast<std::size_t>(y)] = x;
                break;
            }
        }
    }
    std::vector<int> valid;
    valid.reserve(left_edge.size());
    for (int value : left_edge) {
        if (value >= 0) {
            valid.push_back(value);
        }
    }
    if (valid.empty()) {
        return 0;
    }
    std::sort(valid.begin(), valid.end());
    const double limit = valid[valid.size() / 2] - protrude_deg * deg;
    int bands = 0;
    int end = -1;
    for (int y = 0; y < component.box.height; ++y) {
        const int left = left_edge[static_cast<std::size_t>(y)];
        if (left < 0 || left >= limit) {
            continue;
        }
        if (end < 0 || y - end > row_gap_px) {
            ++bands;
        }
        end = y;
    }
    return bands;
}

} // namespace

Features extract_features(const Component& component, const std::vector<float>& lines, double deg) {
    Features features;
    features.box = component.box;
    features.width_deg = component.box.width / deg;
    features.height_deg = component.box.height / deg;
    features.area_deg2 = component.ink / (deg * deg);
    features.fill =
        component.box.area() > 0 ? static_cast<double>(component.ink) / component.box.area() : 0.0;
    features.aspect =
        component.box.width > 0 && component.box.height > 0
            ? static_cast<double>(std::max(component.box.width, component.box.height)) /
                  std::min(component.box.width, component.box.height)
            : 0.0;

    const double top = component.box.y;
    const double bottom = component.box.y1() - 1;
    const double center = (top + bottom) / 2.0;
    features.top_line = nearest_line_index(top, lines);
    features.bottom_line = nearest_line_index(bottom, lines);
    features.line_index = nearest_line_index(center, lines);
    const double edge_top_deg =
        features.top_line >= 0 ? std::abs(top - lines[features.top_line]) / deg : 99.0;
    const double edge_bottom_deg =
        features.bottom_line >= 0 ? std::abs(bottom - lines[features.bottom_line]) / deg : 99.0;

    int below_top = 0;
    int above_bottom = 0;
    for (int y = 0; y < component.box.height; ++y) {
        const double absolute_y = component.box.y + y;
        for (int x = 0; x < component.box.width; ++x) {
            if (component.mask[static_cast<std::size_t>(y) * component.box.width + x] == 0) {
                continue;
            }
            if (features.top_line >= 0 && absolute_y >= lines[features.top_line]) {
                ++below_top;
            }
            if (features.bottom_line >= 0 && absolute_y <= lines[features.bottom_line]) {
                ++above_bottom;
            }
        }
    }
    const double ink_below_top =
        component.ink > 0 ? static_cast<double>(below_top) / component.ink : 0.0;
    const double ink_above_bottom =
        component.ink > 0 ? static_cast<double>(above_bottom) / component.ink : 0.0;

    constexpr double kLineSnap = 0.3;
    if (edge_top_deg <= kLineSnap && ink_below_top >= 0.75) {
        features.anchor = Features::Anchor::kHang;
    } else if (edge_bottom_deg <= kLineSnap && ink_above_bottom >= 0.75) {
        features.anchor = Features::Anchor::kSit;
    }
    features.hooks = count_hook_bands(component, 0.3, 2, deg);
    return features;
}

std::vector<Component> find_components(const common::Image& image, const std::vector<float>& lines,
                                       double deg, const RestThresholds& thresholds) {
    const double band_top = lines.front() - thresholds.global.band_pad_deg * deg;
    const double band_bottom = lines.back() + thresholds.global.band_pad_deg * deg;
    const int y0 = std::max(0, static_cast<int>(std::floor(band_top)));
    const int y1 = std::min(image.height, static_cast<int>(std::ceil(band_bottom)) + 1);
    if (y1 - y0 < 2) {
        return {};
    }

    cv::Mat gray = staff::to_gray(image);
    const int threshold = otsu_threshold_band(gray, y0, y1);
    cv::Mat binary;
    cv::threshold(gray, binary, threshold, 255, cv::THRESH_BINARY_INV);
    for (float line : lines) {
        const int center = static_cast<int>(std::lround(line));
        for (int row = center - common::kLineRowPadPx; row <= center + common::kLineRowPadPx;
             ++row) {
            if (row >= 0 && row < binary.rows) {
                binary.row(row).setTo(0);
            }
        }
    }
    // 线中心取整可能偏 1px，3px 厚的谱线会留下一条残线，把整小节连成一个连通域。
    // 再按“整行贯通”补抹一次：谱线是唯一横贯全宽的墨迹。
    for (int row = 0; row < binary.rows; ++row) {
        if (cv::countNonZero(binary.row(row)) * 2 >= binary.cols) {
            binary.row(row).setTo(0);
        }
    }

    cv::Mat roi = binary(cv::Rect(0, y0, binary.cols, y1 - y0));
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int label_count =
        cv::connectedComponentsWithStats(roi, labels, stats, centroids, 8, CV_32S);

    std::vector<Component> components;
    const double min_component_area = 0.01 * deg * deg;
    for (int index = 1; index < label_count; ++index) {
        const int area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (static_cast<double>(area) < min_component_area) {
            continue;
        }
        const int left = stats.at<int>(index, cv::CC_STAT_LEFT);
        const int top = stats.at<int>(index, cv::CC_STAT_TOP);
        const int width = stats.at<int>(index, cv::CC_STAT_WIDTH);
        const int height = stats.at<int>(index, cv::CC_STAT_HEIGHT);
        Component component;
        component.box = common::Rect{left, y0 + top, width, height};
        component.mask.assign(static_cast<std::size_t>(width) * height, 0);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                if (labels.at<int>(top + y, left + x) == index) {
                    component.mask[static_cast<std::size_t>(y) * width + x] = 1;
                    ++component.ink;
                }
            }
        }
        components.push_back(std::move(component));
    }
    return merge_fragments(std::move(components), thresholds.global.merge_overlap,
                           thresholds.global.merge_gap_deg, deg);
}

} // namespace aiaomr::measure::detail::rest
