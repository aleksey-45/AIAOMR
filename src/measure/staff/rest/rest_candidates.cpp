#include "../rest_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../../internal/image.hpp"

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

void merge_into(Component& a, const Component& b, std::vector<uint8_t>& scratch) {
    // 连通域框宽高 >= 1，common::unite 与旧并集在可达输入上等价。
    const common::Rect box = common::unite(a.box, b.box);
    // 复用 scratch 的容量：合并后把旧 a.mask 换进 scratch，下一轮再清零使用。
    scratch.assign(static_cast<std::size_t>(box.width) * box.height, 0);
    int ink = 0;
    // 两块依次写入新 mask；只在目标位尚为 0 时计数，省掉最后整框扫一遍 ink。
    const auto blit = [&scratch, &box, &ink](const Component& part) {
        for (int y = 0; y < part.box.height; ++y) {
            const uint8_t* src = part.mask.data() + static_cast<std::size_t>(y) * part.box.width;
            uint8_t* dst = scratch.data() +
                           static_cast<std::size_t>(part.box.y - box.y + y) * box.width +
                           (part.box.x - box.x);
            for (int x = 0; x < part.box.width; ++x) {
                if (src[x] != 0 && dst[x] == 0) {
                    dst[x] = 1;
                    ++ink;
                }
            }
        }
    };
    blit(a);
    blit(b);
    a.box = box;
    a.mask.swap(scratch);
    a.ink = ink;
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
    std::vector<uint8_t> merge_scratch;
    while (changed) {
        changed = false;
        for (std::size_t i = 0; i < components.size() && !changed; ++i) {
            for (std::size_t j = i + 1; j < components.size(); ++j) {
                if (!mergeable(components[i], components[j], overlap_ratio, gap_deg, deg)) {
                    continue;
                }
                merge_into(components[i], components[j], merge_scratch);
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

// 谱线实际墨迹行：只收录在带内具有贯通横 run 的行（触带边或覆盖半带宽；行中心只限定
// 邻线之间的搜索窗）。谱线在该 cut 下不可见时无候选行 → 不擦（本来也非 binary ink）；
// 不再用固定 ±pad 或“整行大半贯通”的二次兜底。
std::vector<int> actual_line_rows(const cv::Mat& binary, const std::vector<float>& lines, int y0) {
    std::vector<int> rows;
    if (lines.empty() || binary.cols < 2 || binary.rows <= 0) {
        return rows;
    }
    // 与 skeleton::detail::line_ink_spans 同口径：行实际墨迹总量 + 触带边或 ≥80% 带宽；
    // 不用最长单 run（TAB/数字打断）或固定 ±pad。线中心只限定邻线搜索窗。
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const int center_abs = static_cast<int>(std::lround(lines[index]));
        const int center = center_abs - y0;
        const int prev_abs =
            index > 0 ? static_cast<int>(std::lround(lines[index - 1])) : center_abs;
        const int next_abs =
            index + 1 < lines.size() ? static_cast<int>(std::lround(lines[index + 1])) : center_abs;
        const int gap_up = index > 0 ? center_abs - prev_abs
                                     : (index + 1 < lines.size() ? next_abs - center_abs : 4);
        const int gap_down = index + 1 < lines.size() ? next_abs - center_abs
                                                      : (index > 0 ? center_abs - prev_abs : 4);
        const int hi = std::clamp(center - std::max(2, gap_up / 2), 0, binary.rows - 1);
        const int lo = std::clamp(center + std::max(2, gap_down / 2), 0, binary.rows - 1);
        if (lo < hi) {
            continue;
        }
        std::vector<int> total(static_cast<std::size_t>(lo - hi + 1), 0);
        std::vector<uint8_t> edge(static_cast<std::size_t>(lo - hi + 1), 0);
        int peak = 0;
        for (int y = hi; y <= lo; ++y) {
            const uchar* row = binary.ptr<uchar>(y);
            int count = 0;
            int first = -1;
            int last = -1;
            for (int x = 0; x < binary.cols; ++x) {
                if (row[x] != 0) {
                    if (first < 0) {
                        first = x;
                    }
                    last = x;
                    ++count;
                }
            }
            total[static_cast<std::size_t>(y - hi)] = count;
            edge[static_cast<std::size_t>(y - hi)] =
                (first == 0 || last == binary.cols - 1) ? 1 : 0;
            peak = std::max(peak, count);
        }
        if (peak <= 0) {
            continue;
        }
        for (int y = hi; y <= lo; ++y) {
            const int count = total[static_cast<std::size_t>(y - hi)];
            if (count <= 0 || count * 2 < peak) {
                continue;
            }
            if (edge[static_cast<std::size_t>(y - hi)] == 0 && count * 10 < binary.cols * 8) {
                continue;
            }
            rows.push_back(y);
        }
    }
    return rows;
}

std::vector<Component> find_components(const cv::Mat& gray, const std::vector<float>& lines,
                                       double deg, const RestThresholds& thresholds) {
    const double band_top = lines.front() - thresholds.global.band_pad_deg * deg;
    const double band_bottom = lines.back() + thresholds.global.band_pad_deg * deg;
    const int y0 = std::max(0, static_cast<int>(std::floor(band_top)));
    const int y1 = std::min(gray.rows, static_cast<int>(std::ceil(band_bottom)) + 1);
    if (y1 - y0 < 2) {
        return {};
    }

    // 只用谱表带的行做 Otsu：V 帧裁片里 TAB 区/灰底会把整图阈值抬高（hanabi cell 24 整休止被吞）。
    const cv::Mat band_gray = gray(cv::Rect(0, y0, gray.cols, y1 - y0));
    // 与旧 band Otsu（返回 best+1 后 INVERSE）相同的包含边界：多包含一个灰度级。
    cv::Mat binary = ink_mask(band_gray, otsu_threshold(band_gray) + 1);
    for (const int row : actual_line_rows(binary, lines, y0)) {
        binary.row(row).setTo(0);
    }

    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int label_count =
        cv::connectedComponentsWithStats(binary, labels, stats, centroids, 8, CV_32S);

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
    std::vector<Component> merged =
        merge_fragments(std::move(components), thresholds.global.merge_overlap,
                        thresholds.global.merge_gap_deg, deg);
    // 合并后的 bbox 决定是否仍贴分析带边（碎片合并可能改变上下界）。
    for (Component& component : merged) {
        component.touches_band_edge = component.box.y == y0 || component.box.y1() == y1;
    }
    return merged;
}

} // namespace aiaomr::measure::detail::rest
