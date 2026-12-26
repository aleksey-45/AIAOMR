#include "beam_scan.hpp"
#include "internal.hpp"

#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <tuple>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "../staff_common.hpp"

// measure/staff：横梁检测（2026-12-21 重写）。
//
// 模型：横梁是连接相邻同向符干自由端的、近似平行的粗墨带族。
//   1. 相邻符干 free-end 连线，沿 x 向符头方向取 y 暗 run；
//   2. 同一 x 上从自由端向内依次是第 1/2/3 层；每层按 x 覆盖切成带；
//   3. 每带用最小二乘拟合中心线，厚度/斜率/覆盖率直接量；
//   4. 合并相邻碎片，认领 stem；按 stem 认领的带数得层数；
//   5. 灰度剖面只用于区分「厚单梁」和「粘连双梁」。
//
// 没有页面自适应阈值、没有逐级 retry、没有诊断计数：阈值都在
// StaffSymbolOptions::Beams（deg 归一化），一层失败不会改全局状态。
namespace aiaomr::measure::detail::staff {
namespace {

struct YRun {
    int top{0};
    int bottom{0};
};

std::vector<YRun> dark_runs_y(const cv::Mat& binary, int x, int start_y, int direction,
                              int max_scan, int max_runs) {
    std::vector<YRun> runs;
    int y = start_y;
    int scanned = 0;
    while (scanned <= max_scan && y >= 0 && y < binary.rows) {
        if (binary.at<uint8_t>(y, x) == 0) {
            y += direction;
            ++scanned;
            continue;
        }
        YRun run;
        run.top = y;
        while (scanned <= max_scan && y >= 0 && y < binary.rows && binary.at<uint8_t>(y, x) != 0) {
            run.bottom = y;
            y += direction;
            ++scanned;
        }
        if (run.top > run.bottom) {
            std::swap(run.top, run.bottom);
        }
        runs.push_back(run);
        if (static_cast<int>(runs.size()) >= max_runs) {
            break;
        }
    }
    return runs;
}

bool fit_line(const std::vector<std::pair<double, double>>& points, double& a, double& b) {
    if (points.size() < 2) {
        return false;
    }
    double sum_x = 0.0;
    double sum_y = 0.0;
    for (const auto& point : points) {
        sum_x += point.first;
        sum_y += point.second;
    }
    const double mean_x = sum_x / static_cast<double>(points.size());
    const double mean_y = sum_y / static_cast<double>(points.size());
    double cov = 0.0;
    double var = 0.0;
    for (const auto& point : points) {
        const double dx = point.first - mean_x;
        cov += dx * (point.second - mean_y);
        var += dx * dx;
    }
    if (var <= 1e-9) {
        return false;
    }
    a = cov / var;
    b = mean_y - a * mean_x;
    return true;
}

double polygon_ink_coverage(const cv::Mat& binary, const std::array<common::PointF, 4>& quad) {
    std::vector<cv::Point> points;
    points.reserve(quad.size());
    for (const common::PointF& point : quad) {
        points.emplace_back(static_cast<int>(std::lround(point.x)),
                            static_cast<int>(std::lround(point.y)));
    }
    const cv::Rect bounds = cv::boundingRect(points) & cv::Rect(0, 0, binary.cols, binary.rows);
    if (bounds.empty()) {
        return 0.0;
    }
    for (cv::Point& point : points) {
        point.x -= bounds.x;
        point.y -= bounds.y;
    }
    cv::Mat mask = cv::Mat::zeros(bounds.size(), CV_8U);
    cv::fillConvexPoly(mask, points, cv::Scalar(255), cv::LINE_8);
    const int mask_area = cv::countNonZero(mask);
    if (mask_area <= 0) {
        return 0.0;
    }
    cv::Mat ink;
    cv::bitwise_and(binary(bounds), mask, ink);
    return static_cast<double>(cv::countNonZero(ink)) / static_cast<double>(mask_area);
}

Params make_params(const std::vector<Stem>& stems, double deg,
                   const StaffSymbolOptions::Beams& options) {
    Params p;
    p.deg = deg;
    p.max_layers = std::max(0, options.max_layers);
    p.max_runs = std::max(6, p.max_layers + 3);
    p.max_scan_px = std::max(2, static_cast<int>(std::lround(options.scan_max_deg * deg)));
    p.lead_px = std::max(1, static_cast<int>(std::lround(options.lead_in_deg * deg)));
    p.max_layer_gap_px =
        std::max(1.0, static_cast<double>(std::lround(options.max_stack_gap_deg * deg)));
    p.max_column_gap_px =
        std::max(2, static_cast<int>(std::lround(options.max_column_gap_deg * deg)));
    p.min_pair_gap_px = std::max(1.0, options.min_pair_gap_deg * deg);
    p.max_pair_gap_px = options.max_pair_gap_deg * deg;
    p.min_thickness_deg = options.thickness_min_deg;
    p.max_thickness_deg = options.thickness_max_deg;
    p.min_width_px = std::max(2, static_cast<int>(std::lround(options.min_layer_width_deg * deg)));
    p.first_layer_width_px = static_cast<int>(std::lround(options.min_width_deg * deg));
    p.min_layer_width_px = static_cast<int>(std::lround(options.min_layer_width_deg * deg));
    p.slope_tol = options.slope_tol;
    p.thickness_min_px = std::max(1.0, options.thickness_min_deg * deg);
    p.thickness_max_px = std::max(p.thickness_min_px, options.thickness_max_deg * deg);
    p.on_staff_line_tol_deg = options.on_staff_line_tol_deg;
    p.on_staff_line_thin_ratio = options.on_staff_line_thin_ratio;
    p.thickness_min_ratio = options.thickness_min_ratio;
    p.thickness_layer_tolerance = options.thickness_layer_tolerance;
    p.attach_tol_px = options.attach_tol_deg * deg;
    p.attach_band_px = options.attach_band_deg * deg;
    p.orphan_tol_px = options.orphan_tol_deg * deg;
    p.min_ink_coverage = options.min_ink_coverage;
    std::vector<double> widths;
    widths.reserve(stems.size());
    for (const Stem& stem : stems) {
        widths.push_back(static_cast<double>(std::max(1, stem.box.width)));
    }
    const double stem_px = widths.empty() ? 1.0 : median(widths);
    p.stem_width_deg =
        std::clamp(stem_px / deg, options.stem_width_min_deg, options.stem_width_max_deg);
    return p;
}

// 两列梁只有两个真实列时补一个中点（不造墨），让三点能拟合；随后仍走全部闸。
void insert_pair_middle(std::vector<Column>& columns) {
    if (columns.size() != 2) {
        return;
    }
    const Column& left = columns[0];
    const Column& right = columns[1];
    Column middle{(left.x + right.x) / 2, (left.top + right.top) / 2,
                  (left.bottom + right.bottom) / 2, std::max(left.thickness, right.thickness)};
    if (middle.thickness >= 1) {
        columns.insert(columns.begin() + 1, middle);
    }
}

bool build_band(std::vector<Column> columns, const cv::Mat& binary, const Params& p, Band& out) {
    insert_pair_middle(columns);
    if (columns.size() < 3) {
        return false;
    }
    std::sort(columns.begin(), columns.end(),
              [](const Column& left, const Column& right) { return left.x < right.x; });
    const int width = columns.back().x - columns.front().x + 1;
    if (width < p.min_width_px) {
        return false;
    }
    std::vector<double> thicknesses;
    thicknesses.reserve(columns.size());
    for (const Column& column : columns) {
        thicknesses.push_back(static_cast<double>(column.thickness));
    }
    const double median_thickness = median(thicknesses);
    if (median_thickness <= 0.0) {
        return false;
    }
    std::vector<std::pair<double, double>> top_points;
    std::vector<std::pair<double, double>> bottom_points;
    std::vector<std::pair<double, double>> centers;
    std::vector<double> filtered;
    for (const Column& column : columns) {
        if (static_cast<double>(column.thickness) < 0.6 * median_thickness ||
            static_cast<double>(column.thickness) > 1.6 * median_thickness) {
            continue;
        }
        top_points.emplace_back(static_cast<double>(column.x), static_cast<double>(column.top));
        bottom_points.emplace_back(static_cast<double>(column.x),
                                   static_cast<double>(column.bottom));
        centers.emplace_back(
            static_cast<double>(column.x),
            0.5 * (static_cast<double>(column.top) + static_cast<double>(column.bottom)));
        filtered.push_back(static_cast<double>(column.thickness));
    }
    if (centers.size() < 3) {
        return false;
    }
    double a_top = 0.0;
    double b_top = 0.0;
    double a_bottom = 0.0;
    double b_bottom = 0.0;
    if (!fit_line(top_points, a_top, b_top) || !fit_line(bottom_points, a_bottom, b_bottom) ||
        std::abs(a_top - a_bottom) > p.slope_tol) {
        return false;
    }
    double a = 0.0;
    double b = 0.0;
    if (!fit_line(centers, a, b)) {
        return false;
    }
    const double cos_slope = 1.0 / std::sqrt(1.0 + a * a);
    const double thickness = median(filtered) * cos_slope;
    if (thickness < p.thickness_min_px || thickness > p.thickness_max_px) {
        return false;
    }
    if (p.stem_width_deg > 0.0 && thickness / p.deg < p.thickness_min_ratio * p.stem_width_deg) {
        return false;
    }
    out = Band{};
    out.columns = std::move(columns);
    out.x0 = out.columns.front().x;
    out.x1 = out.columns.back().x;
    out.a = a;
    out.b = b;
    out.vertical_thickness = median(filtered);
    out.thickness = thickness;
    out.coverage = polygon_ink_coverage(binary, band_quad(out));
    return out.coverage >= p.min_ink_coverage;
}

void scan_pair(const cv::Mat& binary, const std::vector<Stem>& stems, int left, int right,
               const Params& p, std::vector<Band>& bands) {
    if (left < 0 || right < 0 || left == right) {
        return;
    }
    const int left_index = std::min(left, right);
    const int right_index = std::max(left, right);
    const Stem& a_stem = stems[static_cast<std::size_t>(left_index)];
    const Stem& b_stem = stems[static_cast<std::size_t>(right_index)];
    if (p.max_layers == 0 || a_stem.up != b_stem.up) {
        return;
    }
    const double dx = static_cast<double>(b_stem.x) - static_cast<double>(a_stem.x);
    if (std::abs(dx) < p.min_pair_gap_px || std::abs(dx) > p.max_pair_gap_px) {
        return;
    }
    const double y_left = static_cast<double>(a_stem.up ? a_stem.y_top : a_stem.y_bottom);
    const double y_right = static_cast<double>(b_stem.up ? b_stem.y_top : b_stem.y_bottom);
    const double a = (y_right - y_left) / dx;
    const double b = y_left - a * static_cast<double>(a_stem.x);
    const int direction = a_stem.up ? 1 : -1;
    const double slope_factor = std::sqrt(1.0 + a * a);
    const double min_vertical = p.min_thickness_deg * p.deg * slope_factor * 0.5;
    const double max_vertical = p.max_thickness_deg * p.deg * slope_factor * 1.6;
    // 梁厚门槛以下贴着谱线的细 run 是谱线本身：斜梁/部分第二层梁压住谱线时，谱线 run
    // 会被当成 layer0 把真梁挤到下一层并稀释中位厚（M5/M27/M45/M57 实测）。只跳过压在
    // 已知谱线上的细 run；梁端收尖的细 run（M10 bottom 实测 6–7px）仍计入以保住 x 覆盖。
    // 判线容差与厚度比例是具名 options（T35 实测支持 1.0×：on-line accepted 无 <1.0× 列）。
    const auto on_staff_line = [&p](int top, int bottom) {
        const float center = 0.5f * static_cast<float>(top + bottom);
        for (const float line : p.staff_lines) {
            if (std::abs(center - line) <= p.on_staff_line_tol_deg * p.deg) {
                return true;
            }
        }
        return false;
    };
    const double thin_limit = p.thickness_min_px * slope_factor * p.on_staff_line_thin_ratio;

    std::vector<std::vector<Column>> layers(static_cast<std::size_t>(p.max_layers));
    const int x_start = static_cast<int>(std::floor(std::min(a_stem.x, b_stem.x)));
    const int x_end = static_cast<int>(std::ceil(std::max(a_stem.x, b_stem.x)));
    for (int x = std::max(0, x_start); x <= std::min(binary.cols - 1, x_end); ++x) {
        const int start_y = static_cast<int>(std::lround(a * static_cast<double>(x) + b));
        const std::vector<YRun> runs =
            dark_runs_y(binary, x, start_y, direction, p.max_scan_px, p.max_runs);
        if (runs.empty()) {
            continue;
        }
        const int first_start = direction > 0 ? runs.front().top : runs.front().bottom;
        if (std::abs(first_start - start_y) > p.lead_px + 2) {
            continue;
        }
        int prev_end = start_y;
        int layer = 0;
        for (const YRun& run : runs) {
            if (layer >= p.max_layers) {
                break;
            }
            const int run_start = direction > 0 ? run.top : run.bottom;
            const int run_end = direction > 0 ? run.bottom : run.top;
            if (layer > 0 && std::abs(run_start - prev_end) - 1 > p.max_layer_gap_px) {
                break;
            }
            const int thickness = std::abs(run.bottom - run.top) + 1;
            if (thickness < min_vertical) {
                continue;
            }
            if (static_cast<double>(thickness) < thin_limit && on_staff_line(run.top, run.bottom)) {
                continue;
            }
            if (thickness > max_vertical) {
                break;
            }
            layers[static_cast<std::size_t>(layer)].push_back(
                Column{x, run.top, run.bottom, thickness});
            prev_end = run_end;
            ++layer;
        }
    }

    for (std::vector<Column>& columns : layers) {
        if (columns.empty()) {
            continue;
        }
        std::sort(columns.begin(), columns.end(),
                  [](const Column& left_column, const Column& right_column) {
                      return left_column.x < right_column.x;
                  });
        std::vector<Column> group;
        auto flush = [&]() {
            if (group.empty()) {
                return;
            }
            Band band;
            if (build_band(std::move(group), binary, p, band)) {
                band.sources = {left_index, right_index};
                bands.push_back(std::move(band));
            }
            group.clear();
        };
        for (const Column& column : columns) {
            if (!group.empty() && column.x - group.back().x > p.max_column_gap_px) {
                flush();
            }
            group.push_back(column);
        }
        flush();
    }
}

bool same_band(const Band& left, const Band& right, int max_column_gap, double deg) {
    const int overlap_left = std::max(left.x0, right.x0);
    const int overlap_right = std::min(left.x1, right.x1);
    if (overlap_right < overlap_left) {
        const int gap = std::max(left.x0, right.x0) - std::min(left.x1, right.x1);
        if (gap > max_column_gap) {
            return false;
        }
    }
    const double x = 0.5 * (static_cast<double>(overlap_left) + static_cast<double>(overlap_right));
    const double left_y = left.a * x + left.b;
    const double right_y = right.a * x + right.b;
    const double tolerance =
        std::min(0.75 * std::max(left.vertical_thickness, right.vertical_thickness), 0.35 * deg);
    return std::abs(left_y - right_y) <= tolerance;
}

void merge_bands(std::vector<Band>& bands, const cv::Mat& binary, const Params& p) {
    std::sort(bands.begin(), bands.end(), [](const Band& left, const Band& right) {
        const double left_y = left.a * static_cast<double>(left.x0) + left.b;
        const double right_y = right.a * static_cast<double>(right.x0) + right.b;
        return std::tie(left.x0, left.x1, left_y, left.a, left.sources) <
               std::tie(right.x0, right.x1, right_y, right.a, right.sources);
    });
    std::vector<Band> merged;
    merged.reserve(bands.size());
    for (Band& band : bands) {
        bool joined = false;
        for (auto target = merged.rbegin(); target != merged.rend(); ++target) {
            const int x_gap = std::max(target->x0, band.x0) - std::min(target->x1, band.x1);
            if (x_gap > p.max_column_gap_px ||
                !same_band(*target, band, p.max_column_gap_px, p.deg)) {
                continue;
            }
            std::vector<Column> columns = target->columns;
            columns.insert(columns.end(), band.columns.begin(), band.columns.end());
            std::vector<int> sources = target->sources;
            sources.insert(sources.end(), band.sources.begin(), band.sources.end());
            Band candidate;
            if (build_band(std::move(columns), binary, p, candidate)) {
                candidate.sources = std::move(sources);
                *target = std::move(candidate);
                joined = true;
                break;
            }
        }
        if (!joined) {
            merged.push_back(std::move(band));
        }
    }
    bands = std::move(merged);
}

} // namespace

int profile_at(const cv::Mat& ink, const Band& band, double x) {
    if (ink.empty() || ink.type() != CV_32F) {
        return 0;
    }
    const int column = std::clamp(static_cast<int>(std::lround(x)), 0, ink.cols - 1);
    const double center = band.a * x + band.b;
    // 只在梁带自身厚度内数峰：旧窗口下/上各多留 1–2px，斜梁下缘贴谱线时会把谱线
    // 算成第二个峰（M41 单梁误补成 16 分；M5 单梁同病），层数只能来自带内墨。
    const double half = 0.5 * band.vertical_thickness;
    const int y0 = std::max(0, static_cast<int>(std::ceil(center - half)));
    const int y1 = std::min(ink.rows, static_cast<int>(std::floor(center + half)) + 1);
    if (y1 - y0 < 3) {
        return 0;
    }
    constexpr float kPeak = 0.55f;
    constexpr float kValley = 0.72f;
    int runs = 0;
    int run_length = 0;
    bool in_peak = false;
    for (int y = y0; y < y1; ++y) {
        const float value = ink.at<float>(y, column);
        if (value >= kPeak) {
            ++run_length;
            in_peak = true;
        } else if (value <= kValley) {
            if (in_peak && run_length >= 2) {
                ++runs;
            }
            in_peak = false;
            run_length = 0;
        }
    }
    if (in_peak && run_length >= 2) {
        ++runs;
    }
    return runs;
}

void detect_beams(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                  std::vector<Stem>& stems, const StaffSymbolOptions::Beams& options,
                  std::vector<BeamMark>& beams) {
    detect_beams(binary, cv::Mat(), deg, staff_lines, stems, options, beams);
}

void detect_beams(const cv::Mat& binary, const cv::Mat& ink_float, double deg,
                  const std::vector<float>& staff_lines, std::vector<Stem>& stems,
                  const StaffSymbolOptions::Beams& options, std::vector<BeamMark>& beams) {
    (void)staff_lines;
    beams.clear();
    for (Stem& stem : stems) {
        stem.beam_layers = 0;
    }
    if (binary.empty() || deg <= 0.0 || stems.empty()) {
        return;
    }
    Params p = make_params(stems, deg, options);
    p.staff_lines = staff_lines;
    if (p.max_layers == 0 || p.max_pair_gap_px <= 0.0) {
        return;
    }

    std::vector<int> order(stems.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&stems](int left, int right) {
        return stems[static_cast<std::size_t>(left)].x < stems[static_cast<std::size_t>(right)].x;
    });
    std::vector<Band> bands;
    for (std::size_t index = 0; index + 1 < order.size(); ++index) {
        std::size_t next = index + 1;
        while (next < order.size() && (stems[static_cast<std::size_t>(order[next])].x <=
                                           stems[static_cast<std::size_t>(order[index])].x ||
                                       stems[static_cast<std::size_t>(order[next])].up !=
                                           stems[static_cast<std::size_t>(order[index])].up)) {
            ++next;
        }
        if (next < order.size()) {
            scan_pair(binary, stems, order[index], order[next], p, bands);
        }
    }
    if (bands.empty()) {
        return;
    }
    merge_bands(bands, binary, p);
    assign_stems(bands, stems, p);
    if (bands.empty()) {
        return;
    }
    assign_layers_and_collect(bands, stems, ink_float, p, beams);
}

} // namespace aiaomr::measure::detail::staff
