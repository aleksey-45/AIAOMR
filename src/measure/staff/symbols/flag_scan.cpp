#include "flag_scan.hpp"
#include "flag_internal.hpp"

#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::staff {
namespace {

struct ComponentFlag {
    std::vector<common::PointF> ink;
    common::Rect box;
    float root_x{0.0f};
    float root_y{0.0f};
    bool valid{false};
};

// 从 stem 自由端右侧取 ROI；连通块包含 stem 根部到符尾钩的整段墨迹。
// 先保留 staff line 让连通性成立，选出根块后再剔除谱线行/stem 列。
ComponentFlag extract_component(const cv::Mat& binary, const Stem& stem, double deg,
                                const StaffSymbolOptions::Flags& options) {
    ComponentFlag out;
    if (binary.empty() || deg <= 0.0) {
        return out;
    }
    const int free_y = static_cast<int>(std::lround(stem.up ? stem.y_top : stem.y_bottom));
    const int direction = stem.up ? 1 : -1;
    const int stem_right = stem.box.x + stem.box.width;
    const int x0 = std::max(static_cast<int>(std::lround(stem.x)) + 1, stem_right);
    const int max_width = std::max(4, static_cast<int>(std::lround(options.max_width_deg * deg)));
    const int max_len = std::max(4, static_cast<int>(std::lround(options.max_len_deg * deg)));
    const int x1 = std::min(binary.cols, x0 + max_width);
    const int y_a = std::clamp(free_y, 0, binary.rows - 1);
    const int y_b = std::clamp(free_y + direction * max_len, 0, binary.rows - 1);
    const int y0 = std::min(y_a, y_b);
    const int y1 = std::max(y_a, y_b) + 1;
    const int min_box = deg_px(options.min_box_deg, deg, 2);
    if (x1 - x0 < min_box || y1 - y0 < min_box) {
        return out;
    }
    const cv::Rect roi_rect(x0, y0, x1 - x0, y1 - y0);
    const cv::Mat roi = binary(roi_rect).clone();
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(roi, labels, stats, centroids, 8, CV_32S);
    if (count <= 1) {
        return out;
    }
    // root：自由端附近、stem 右侧 1..4px 的暗像素所在连通块。
    std::vector<int> selected;
    // 符尾体可能从自由端下方约 0.6-0.8deg 才开始弯出去（V 帧大字尾尤其明显），
    // root 搜索带取 0.8deg，保证能找到粘在符干上的符尾根。
    const int root_pad = std::max(3, static_cast<int>(std::lround(0.8 * deg)));
    const int root_x_end = std::min(x1, x0 + root_pad);
    const int root_y0 = std::max(y0, free_y - root_pad);
    const int root_y1 = std::min(y1 - 1, free_y + root_pad);
    for (int y = root_y0; y <= root_y1; ++y) {
        for (int x = x0; x < root_x_end; ++x) {
            if (!is_dark(roi, x - x0, y - y0)) {
                continue;
            }
            const int label = labels.at<int>(y - y0, x - x0);
            if (label <= 0) {
                continue;
            }
            if (std::find(selected.begin(), selected.end(), label) == selected.end()) {
                selected.push_back(label);
            }
        }
    }
    if (selected.empty()) {
        return out;
    }
    int min_x = std::numeric_limits<int>::max();
    int max_x = std::numeric_limits<int>::min();
    int min_y = std::numeric_limits<int>::max();
    int max_y = std::numeric_limits<int>::min();
    int area = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const int label = labels.at<int>(y - y0, x - x0);
            if (std::find(selected.begin(), selected.end(), label) == selected.end()) {
                continue;
            }
            if (x < stem_right) {
                continue;
            }
            out.ink.push_back(common::PointF{static_cast<float>(x), static_cast<float>(y)});
            min_x = std::min(min_x, x);
            max_x = std::max(max_x, x);
            min_y = std::min(min_y, y);
            max_y = std::max(max_y, y);
            ++area;
        }
    }
    // 面积阈值必须按 deg^2 归一（M-74：原 0.10*deg 是长度当面积）。
    // 默认 0.015deg^2 在常见 deg≈17 时约 4px^2（与原 max(4, ...) 对齐），随缩放正确变化。
    const int min_area =
        std::max(1, static_cast<int>(std::lround(options.min_root_area_deg2 * deg * deg)));
    if (area < min_area || max_x - min_x + 1 < min_box || max_y - min_y + 1 < min_box) {
        return out;
    }
    out.box = common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};
    out.root_x = stem.x;
    out.root_y = static_cast<float>(free_y);
    out.valid = true;
    return out;
}

std::vector<std::vector<common::PointF>>
split_ink_by_bands(const std::vector<common::PointF>& ink, int hook_count, common::PointF root,
                   double deg, const StaffSymbolOptions::Flags& options) {
    if (hook_count <= 1 || ink.size() < deg_area(options.min_ink_area_deg2, deg, 8)) {
        return {ink};
    }
    std::vector<float> ys;
    ys.reserve(ink.size());
    for (const common::PointF& point : ink) {
        ys.push_back(point.y);
    }
    std::sort(ys.begin(), ys.end());
    std::vector<double> centers;
    centers.reserve(hook_count);
    for (int k = 0; k < hook_count; ++k) {
        const double t = (static_cast<double>(k) + 0.5) / hook_count;
        const std::size_t index =
            std::min(ys.size() - 1, static_cast<std::size_t>(t * static_cast<double>(ys.size())));
        centers.push_back(ys[index]);
    }
    for (int iteration = 0; iteration < 8; ++iteration) {
        std::vector<double> sums(hook_count, 0.0);
        std::vector<int> counts(hook_count, 0);
        for (float y : ys) {
            int best = 0;
            double best_distance = std::abs(static_cast<double>(y) - centers[0]);
            for (int k = 1; k < hook_count; ++k) {
                const double distance = std::abs(static_cast<double>(y) - centers[k]);
                if (distance < best_distance) {
                    best_distance = distance;
                    best = k;
                }
            }
            sums[best] += y;
            ++counts[best];
        }
        for (int k = 0; k < hook_count; ++k) {
            if (counts[k] > 0) {
                centers[k] = sums[k] / counts[k];
            }
        }
    }
    std::vector<std::vector<common::PointF>> groups(static_cast<std::size_t>(hook_count));
    for (const common::PointF& point : ink) {
        int best = 0;
        double best_distance = std::abs(static_cast<double>(point.y) - centers[0]);
        for (int k = 1; k < hook_count; ++k) {
            const double distance = std::abs(static_cast<double>(point.y) - centers[k]);
            if (distance < best_distance) {
                best_distance = distance;
                best = k;
            }
        }
        groups[static_cast<std::size_t>(best)].push_back(point);
    }
    groups[0].push_back(root);
    for (const auto& group : groups) {
        if (group.size() < deg_area(options.min_group_area_deg2, deg, 6)) {
            return {ink};
        }
    }
    return groups;
}

} // namespace

void detect_flags(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                  std::vector<Stem>& stems, const StaffSymbolOptions::Flags& options,
                  std::vector<FlagMark>& flags) {
    flags.clear();
    for (Stem& stem : stems) {
        if (stem.beam_layers > 0) {
            stem.flag_hooks = 0;
        } else if (stem.beam_layers < 0) {
            stem.flag_hooks = -1;
        }
    }
    const cv::Mat line_mask = pure_staff_line_mask(binary, staff_lines);
    for (std::size_t stem_index = 0; stem_index < stems.size(); ++stem_index) {
        Stem& stem = stems[stem_index];
        if (stem.beam_layers != 0) {
            continue;
        }
        ComponentFlag component = extract_component(binary, stem, deg, options);
        if (!component.valid) {
            stem.flag_hooks = 0;
            continue;
        }
        // 连通块必须先在原始墨迹上取，避免 clean 把高音区跨谱线的符尾从 stem 切断。
        // 取到块后再剔除纯谱线像素。
        std::vector<common::PointF> cleaned_ink;
        cleaned_ink.reserve(component.ink.size());
        for (const common::PointF& point : component.ink) {
            const int x = static_cast<int>(std::lround(point.x));
            const int y = static_cast<int>(std::lround(point.y));
            if (x >= 0 && y >= 0 && x < line_mask.cols && y < line_mask.rows &&
                line_mask.at<uint8_t>(y, x) != 0) {
                continue;
            }
            cleaned_ink.push_back(point);
        }
        if (cleaned_ink.size() < deg_area(options.min_group_area_deg2, deg, 6)) {
            stem.flag_hooks = 0;
            continue;
        }
        component.ink = std::move(cleaned_ink);
        {
            int min_x = std::numeric_limits<int>::max();
            int max_x = std::numeric_limits<int>::min();
            int min_y = std::numeric_limits<int>::max();
            int max_y = std::numeric_limits<int>::min();
            for (const common::PointF& point : component.ink) {
                const int x = static_cast<int>(std::lround(point.x));
                const int y = static_cast<int>(std::lround(point.y));
                min_x = std::min(min_x, x);
                max_x = std::max(max_x, x);
                min_y = std::min(min_y, y);
                max_y = std::max(max_y, y);
            }
            const int width = max_x - min_x + 1;
            const int height = max_y - min_y + 1;
            // 符尾是较大的弯钩：宽度/高度都有下限。横条（partial 梁 stub，26x12）和
            // 符干抗锯齿细条（5x50）会被高度/宽度下限排除；真实符尾在 deg=17 时约
            // 17-27 x 22-69 px（gallery 实测）。
            const double min_width = std::max(3.0, options.min_glyph_width_deg * deg);
            const double min_height = std::max(3.0, options.min_glyph_height_deg * deg);
            if (static_cast<double>(width) < min_width ||
                static_cast<double>(height) < min_height) {
                stem.flag_hooks = 0;
                continue;
            }
        }

        const BayResult bays = count_flag_bays(component.ink, deg, options);
        const int hook_count = std::clamp(1 + bays.count, 1, 3);
        const std::vector<std::vector<common::PointF>> hook_groups =
            split_ink_by_bands(component.ink, hook_count,
                               common::PointF{component.root_x, component.root_y}, deg, options);
        stem.flag_hooks = std::min(hook_count, static_cast<int>(hook_groups.size()));
        for (std::size_t hook = 0; hook < hook_groups.size(); ++hook) {
            FlagMark mark;
            mark.stem_index = static_cast<int>(stem_index);
            mark.hook_index = static_cast<int>(hook) + 1;
            mark.ink = hook_groups[hook];
            mark.ink.push_back(common::PointF{component.root_x, component.root_y});
            int min_x = std::numeric_limits<int>::max();
            int max_x = std::numeric_limits<int>::min();
            int min_y = std::numeric_limits<int>::max();
            int max_y = std::numeric_limits<int>::min();
            for (const common::PointF& point : mark.ink) {
                const int x = static_cast<int>(std::lround(point.x));
                const int y = static_cast<int>(std::lround(point.y));
                min_x = std::min(min_x, x);
                max_x = std::max(max_x, x);
                min_y = std::min(min_y, y);
                max_y = std::max(max_y, y);
            }
            mark.box = common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};
            // 中心线从 stem 自由端开始，再按列取实际墨迹均值；只用于几何/调试，染色用 ink。
            std::map<int, std::pair<double, int>> columns;
            columns[static_cast<int>(std::lround(component.root_x))] = {component.root_y, 1};
            for (const common::PointF& point : mark.ink) {
                const int x = static_cast<int>(std::lround(point.x));
                auto& column = columns[x];
                column.first += static_cast<double>(point.y);
                ++column.second;
            }
            mark.centerline.reserve(columns.size());
            for (const auto& [x, value] : columns) {
                mark.centerline.push_back(common::PointF{
                    static_cast<float>(x),
                    static_cast<float>(value.first / static_cast<double>(value.second))});
            }
            flags.push_back(std::move(mark));
        }
    }
}

} // namespace aiaomr::measure::detail::staff
