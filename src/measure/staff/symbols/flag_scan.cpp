#include "flag_scan.hpp"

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

// 符尾判据里的“大小”一律按 deg 归一，不写死像素：同一形状在 P（deg 24-31）与 V（deg 17-21）
// 下含义必须一致。注释里的像素是 deg=17 时的等效值（旧代码写死的就是这些值）。
constexpr double kMinRoiDeg = 0.24;              // 4px
constexpr double kMinInkAreaDeg2 = 0.042;        // 12px
constexpr double kMinGroupAreaDeg2 = 0.028;      // 8px
constexpr double kMinBoxDeg = 0.24;              // 4px
constexpr double kBayMaxThicknessDeg = 0.18;     // 3px
constexpr double kMinBarrierThicknessDeg = 0.06; // 1px

int deg_px(double ratio, double deg, int floor_px) {
    return std::max(floor_px, static_cast<int>(std::lround(ratio * deg)));
}

int deg_area(double ratio, double deg, int floor_px) {
    return std::max(floor_px, static_cast<int>(std::lround(ratio * deg * deg)));
}

} // namespace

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
    const int min_box = deg_px(kMinBoxDeg, deg, 2);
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
    constexpr double kFlagMinAreaDeg2 = 0.015;
    const int min_area = std::max(1, static_cast<int>(std::lround(kFlagMinAreaDeg2 * deg * deg)));
    if (area < min_area || max_x - min_x + 1 < min_box || max_y - min_y + 1 < min_box) {
        return out;
    }
    out.box = common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};
    out.root_x = stem.x;
    out.root_y = static_cast<float>(free_y);
    out.valid = true;
    return out;
}

std::vector<std::vector<common::PointF>> split_ink_by_bands(const std::vector<common::PointF>& ink,
                                                            int hook_count, common::PointF root,
                                                            double deg) {
    if (hook_count <= 1 || ink.size() < deg_area(kMinInkAreaDeg2, deg, 8)) {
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
        if (group.size() < deg_area(kMinGroupAreaDeg2, deg, 6)) {
            return {ink};
        }
    }
    return groups;
}

struct BayResult {
    int count{0};
};

BayResult count_flag_bays(const std::vector<common::PointF>& ink, double deg) {
    BayResult result;
    if (deg <= 0.0 || ink.size() < deg_area(kMinInkAreaDeg2, deg, 8)) {
        return result;
    }
    int min_x = std::numeric_limits<int>::max();
    int max_x = std::numeric_limits<int>::min();
    int min_y = std::numeric_limits<int>::max();
    int max_y = std::numeric_limits<int>::min();
    for (const common::PointF& point : ink) {
        const int x = static_cast<int>(std::lround(point.x));
        const int y = static_cast<int>(std::lround(point.y));
        min_x = std::min(min_x, x);
        max_x = std::max(max_x, x);
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    }
    const int margin = std::max(1, static_cast<int>(std::lround(0.15 * deg)));
    min_x = std::max(0, min_x - margin);
    min_y = std::max(0, min_y - margin);
    max_x += margin + std::max(1, static_cast<int>(std::lround(0.15 * deg)));
    max_y += margin;
    const int width = max_x - min_x + 1;
    const int height = max_y - min_y + 1;
    if (width < deg_px(kMinBoxDeg, deg, 3) || height < deg_px(kMinBoxDeg, deg, 3)) {
        return result;
    }
    cv::Mat barrier = cv::Mat::zeros(height, width, CV_8U);
    for (const common::PointF& point : ink) {
        const int x = static_cast<int>(std::lround(point.x)) - min_x;
        const int y = static_cast<int>(std::lround(point.y)) - min_y;
        if (x >= 0 && y >= 0 && x < width && y < height) {
            barrier.at<uint8_t>(y, x) = 255;
        }
    }
    // 细长水平线（staff/ledger）在白区连通性里可穿越；不删真实笔画。
    for (int y = 0; y < height; ++y) {
        int run_start = -1;
        for (int x = 0; x <= width; ++x) {
            const bool dark = x < width && barrier.at<uint8_t>(y, x) != 0;
            if (dark && run_start < 0) {
                run_start = x;
            }
            if (!dark && run_start >= 0) {
                const int run_len = x - run_start;
                if (run_len >= std::max(6, width * 2 / 3)) {
                    int thickness = 1;
                    for (int offset = 1; offset <= 2; ++offset) {
                        bool above = false;
                        bool below = false;
                        for (int xx = run_start; xx < x; ++xx) {
                            above = above ||
                                    (y - offset >= 0 && barrier.at<uint8_t>(y - offset, xx) != 0);
                            below = below || (y + offset < height &&
                                              barrier.at<uint8_t>(y + offset, xx) != 0);
                        }
                        if (above || below) {
                            ++thickness;
                        }
                    }
                    if (thickness <= deg_px(kBayMaxThicknessDeg, deg, 2)) {
                        for (int xx = run_start; xx < x; ++xx) {
                            barrier.at<uint8_t>(y, xx) = 0;
                        }
                    }
                }
                run_start = -1;
            }
        }
    }
    cv::Mat white = cv::Mat::zeros(height, width, CV_8U);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (barrier.at<uint8_t>(y, x) == 0) {
                white.at<uint8_t>(y, x) = 255;
            }
        }
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(white, labels, stats, centroids, 8, CV_32S);
    if (count <= 1) {
        return result;
    }
    cv::Mat bay_distance;
    cv::Mat barrier_distance;
    cv::distanceTransform(white, bay_distance, cv::DIST_L2, 5);
    cv::distanceTransform(barrier, barrier_distance, cv::DIST_L2, 5);
    const int min_area = std::max(4, static_cast<int>(std::lround(0.04 * deg * deg)));
    const int max_area = static_cast<int>(width * height * 0.55);
    std::vector<std::pair<float, float>> bays; // center_y, bay area
    for (int label = 1; label < count; ++label) {
        const int area = stats.at<int>(label, cv::CC_STAT_AREA);
        if (area < min_area || area > max_area) {
            continue;
        }
        const int x = stats.at<int>(label, cv::CC_STAT_LEFT);
        const int y = stats.at<int>(label, cv::CC_STAT_TOP);
        const int w = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int h = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        const bool touch_left = x == 0;
        const bool touch_top = y == 0;
        const bool touch_right = x + w >= width;
        const bool touch_bottom = y + h >= height;
        bool valid = false;
        if (!touch_left && !touch_top && !touch_right && !touch_bottom) {
            valid = true; // enclosed hole
        } else if (touch_right && !touch_left && !touch_top && !touch_bottom) {
            valid = true; // right-open bay
        }
        if (!valid) {
            continue;
        }
        int contact = 0;
        double barrier_sum = 0.0;
        int barrier_count = 0;
        for (int yy = y; yy < y + h; ++yy) {
            for (int xx = x; xx < x + w; ++xx) {
                if (labels.at<int>(yy, xx) != label) {
                    continue;
                }
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = xx + dx;
                        const int ny = yy + dy;
                        if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                            continue;
                        }
                        if (barrier.at<uint8_t>(ny, nx) != 0) {
                            ++contact;
                            double local_barrier = 0.0;
                            const int radius = 3;
                            for (int oy = -radius; oy <= radius; ++oy) {
                                for (int ox = -radius; ox <= radius; ++ox) {
                                    const int bx = nx + ox;
                                    const int by = ny + oy;
                                    if (bx < 0 || by < 0 || bx >= width || by >= height) {
                                        continue;
                                    }
                                    if (barrier.at<uint8_t>(by, bx) != 0) {
                                        local_barrier =
                                            std::max(local_barrier,
                                                     2.0 * barrier_distance.at<float>(by, bx));
                                    }
                                }
                            }
                            barrier_sum += local_barrier;
                            ++barrier_count;
                            break;
                        }
                    }
                }
            }
        }
        const double perimeter = static_cast<double>(std::max(1, 2 * (w + h)));
        if (contact <= 0 || contact / perimeter < 0.10 || barrier_count < 3) {
            continue;
        }
        double local_bay_thickness = 0.0;
        {
            double max_bay = 0.0;
            for (int yy = y; yy < y + h; ++yy) {
                for (int xx = x; xx < x + w; ++xx) {
                    if (labels.at<int>(yy, xx) == label) {
                        max_bay = std::max(max_bay, 2.0 * bay_distance.at<float>(yy, xx));
                    }
                }
            }
            local_bay_thickness = max_bay;
        }
        const double barrier_thickness = barrier_sum / static_cast<double>(barrier_count);
        if (!flag_bay_thickness_accepted(local_bay_thickness, barrier_thickness, deg)) {
            continue;
        }
        bays.emplace_back(static_cast<float>(centroids.at<double>(label, 1)),
                          static_cast<float>(area));
    }
    std::sort(bays.begin(), bays.end(),
              [](const auto& left, const auto& right) { return left.first < right.first; });
    result.count = std::min(2, static_cast<int>(bays.size()));
    return result;
}

} // namespace

bool flag_bay_thickness_accepted(double bay_thickness_px, double barrier_thickness_px, double deg) {
    if (deg <= 0.0 || bay_thickness_px <= 0.0 || barrier_thickness_px <= 0.0) {
        return false;
    }
    // 白区厚度按 deg 归一：真符尾钩间白区实测约 0.33–0.42deg（P deg17 与 deg30 一致）。
    // 不用 white/dark 厚度比值：dark 厚度是 2×distanceTransform 的局部最大，光栅化会随
    // 分辨率放大（deg17 0.28–0.32deg vs deg30 0.22–0.24deg），同一比值在高分辨率下
    // 反而把真符尾白区（1.55–1.61）拒掉。单位统一为 deg 后 P/V/任意缩放同一含义。
    constexpr double kBayThicknessMinDeg = 0.18;
    constexpr double kBayThicknessMaxDeg = 0.60;
    const double bay_thickness_deg = bay_thickness_px / deg;
    return bay_thickness_deg >= kBayThicknessMinDeg && bay_thickness_deg <= kBayThicknessMaxDeg &&
           barrier_thickness_px >= std::max(1.0, kMinBarrierThicknessDeg * deg);
}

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
        if (cleaned_ink.size() < deg_area(kMinGroupAreaDeg2, deg, 6)) {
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
            const double min_width = std::max(3.0, 0.55 * deg);
            const double min_height = std::max(3.0, 0.90 * deg);
            if (static_cast<double>(width) < min_width ||
                static_cast<double>(height) < min_height) {
                stem.flag_hooks = 0;
                continue;
            }
        }

        const BayResult bays = count_flag_bays(component.ink, deg);
        const int hook_count = std::clamp(1 + bays.count, 1, 3);
        const std::vector<std::vector<common::PointF>> hook_groups = split_ink_by_bands(
            component.ink, hook_count, common::PointF{component.root_x, component.root_y}, deg);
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
