#include "beam_scan.hpp"

#include "beam_geometry.hpp"
#include "staff_common.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>


// measure/staff：横梁检测。
//
// 入口是相邻同向 stem 的自由端连线，而不是固定 stem.x 的逐行/逐列扫描：
//   1. 两 stem 顶点连线给出梁的斜率和 x 覆盖；
//   2. x 沿斜线推进，每个 x 仍沿 y 向符头方向取墨段；
//   3. 同一 x 上从自由端向内依次得到第 1/2/3 层；
//   4. 每层按自己的 x 覆盖成为独立带，单 stem 的 x+1/x+2 局部层因此能保留；
//   5. 最后按平行四边形 mask 内的墨迹覆盖率放行。
//
// 不擦任何像素，不做全图行/列排除。

namespace aiaomr::measure::detail::staff {
namespace {



struct YRun {
    int top{0};
    int bottom{0};
};

struct LayerColumn {
    int x{0};
    int top{0};
    int bottom{0};
    int thickness{0};
};

struct Band {
    int x0{0};
    int x1{0};
    int width{0};
    double a{0.0};
    double b{0.0};
    double vertical_thickness{0.0};
    double thickness{0.0};  // 垂直于梁的厚度
    double coverage{0.0};
    std::vector<LayerColumn> columns;
    std::vector<int> sources;
    std::vector<int> stems;
};

std::vector<YRun> dark_runs_y(const cv::Mat& binary, int x, int start_y, int direction,
                              int max_scan) {
    std::vector<YRun> runs;
    int y = start_y;
    int scanned = 0;
    while (scanned <= max_scan && y >= 0 && y < binary.rows) {
        if (!is_dark(binary, x, y)) {
            y += direction;
            ++scanned;
            continue;
        }
        YRun run;
        run.top = y;
        while (scanned <= max_scan && y >= 0 && y < binary.rows &&
               is_dark(binary, x, y)) {
            run.bottom = y;
            y += direction;
            ++scanned;
        }
        if (run.top > run.bottom) {
            std::swap(run.top, run.bottom);
        }
        runs.push_back(run);
        if (runs.size() >= 6) {
            break;
        }
    }
    return runs;
}

std::array<common::PointF, 4> band_quad(const Band& band) {
    const double half = 0.5 * band.vertical_thickness;
    const double y0 = band.a * static_cast<double>(band.x0) + band.b;
    const double y1 = band.a * static_cast<double>(band.x1) + band.b;
    return {
        common::PointF{static_cast<float>(band.x0), static_cast<float>(y0 - half)},
        common::PointF{static_cast<float>(band.x1), static_cast<float>(y1 - half)},
        common::PointF{static_cast<float>(band.x1), static_cast<float>(y1 + half)},
        common::PointF{static_cast<float>(band.x0), static_cast<float>(y0 + half)},
    };
}

// M-79：按本页/本行实测 stem 宽与梁厚自适应阈值（不按 unit/文件名分支）。
// 每个阈值仍保留 1px AA 下限；P 清晰谱的梁厚/stem 宽度接近旧标定，行为自然不变。
struct BeamAdaptive {
    double thickness_min_px{0.0};
    double thickness_max_px{0.0};
    double stem_width_deg{0.0};
    double ratio_max{0.0};
    double slope_tol{0.0};
    int min_width_px{2};
    double max_pair_gap_px{0.0};
    // M-79：env 开关下统计被拒阶段（只诊断，不改阈值）。
    int pairs_seen{0};
    int rej_pair_up{0};
    int rej_pair_gap{0};
    int rej_pair_gap_adaptive{0};
    int rej_columns{0};
    int rej_width{0};
    int rej_thickness{0};
    int rej_slope{0};
    int rej_ratio{0};
    int rej_assign_single{0};
    int rej_assign_multi{0};
    int layer_skipped_width{0};
    int layer_max_break{0};
    int rej_columns_pair_filled{0};
    int stems_layers_sum{0};
    int band_layers_sum{0};
};

BeamAdaptive measure_beam_adaptive(const cv::Mat& binary, double deg,
                                   const std::vector<Stem>& stems,
                                   const StaffSymbolOptions::Beams& options) {
    BeamAdaptive adaptive;
    const int min_width_default =
        std::max(2, static_cast<int>(std::lround(options.min_layer_width_deg * deg)));
    adaptive.min_width_px = min_width_default;
    adaptive.max_pair_gap_px = options.max_pair_gap_deg * deg;
    adaptive.thickness_min_px = std::max(1.0, options.thickness_min_deg * deg);
    adaptive.thickness_max_px = std::max(adaptive.thickness_min_px,
                                         options.thickness_max_deg * deg);
    adaptive.stem_width_deg = std::max(options.stem_width_min_deg, 0.0);
    adaptive.ratio_max = options.thickness_max_ratio;
    adaptive.slope_tol = options.slope_tol;
    if (deg <= 0.0 || stems.empty() || binary.empty()) {
        return adaptive;
    }
    // stem 宽中位（px）：只用实际框宽，不再 clamp 下限；1px AA 由后续 /deg 后的 floor 提供。
    std::vector<double> stem_widths;
    std::vector<double> spacings;
    std::vector<double> beam_thickness;
    std::vector<double> xs;
    stem_widths.reserve(stems.size());
    xs.reserve(stems.size());
    for (const Stem& stem : stems) {
        stem_widths.push_back(static_cast<double>(std::max(1, stem.box.width)));
        xs.push_back(static_cast<double>(stem.x));
    }
    std::sort(xs.begin(), xs.end());
    for (std::size_t i = 1; i < xs.size(); ++i) {
        const double dx = xs[i] - xs[i - 1];
        if (dx > 0.5) {
            spacings.push_back(dx);
        }
    }
    // 梁厚实测：取相邻 stem 中点、自由端高度附近，量竖直暗 run（梁横跨两 stem）。
    std::vector<int> thickness_order(stems.size());
    for (std::size_t i = 0; i < thickness_order.size(); ++i) {
        thickness_order[i] = static_cast<int>(i);
    }
    std::sort(thickness_order.begin(), thickness_order.end(), [&stems](int a, int b) {
        return stems[static_cast<std::size_t>(a)].x < stems[static_cast<std::size_t>(b)].x;
    });
    for (std::size_t k = 0; k + 1 < thickness_order.size(); ++k) {
        const Stem& a = stems[static_cast<std::size_t>(thickness_order[k])];
        const Stem& b = stems[static_cast<std::size_t>(thickness_order[k + 1])];
        if (a.up != b.up) {
            continue;
        }
        const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
        if (dx <= 1.0 || dx > 12.0 * deg) {
            continue;
        }
        const int x = std::clamp(
            static_cast<int>(std::lround(0.5 * (static_cast<double>(a.x) + b.x))), 0,
            binary.cols - 1);
        const double y_ref = a.up ? 0.5 * (static_cast<double>(a.y_top) + b.y_top)
                                  : 0.5 * (static_cast<double>(a.y_bottom) + b.y_bottom);
        const int radius = std::max(2, static_cast<int>(std::lround(0.6 * deg)));
        int seed = -1;
        for (int dy = -radius; dy <= radius && seed < 0; ++dy) {
            const int y = static_cast<int>(std::lround(y_ref)) + dy;
            if (y >= 0 && y < binary.rows && binary.at<uint8_t>(y, x) != 0) {
                seed = y;
            }
        }
        if (seed < 0) {
            continue;
        }
        int top = seed;
        int bottom = seed;
        while (top > 0 && binary.at<uint8_t>(top - 1, x) != 0) {
            --top;
        }
        while (bottom + 1 < binary.rows && binary.at<uint8_t>(bottom + 1, x) != 0) {
            ++bottom;
        }
        const int thickness = bottom - top + 1;
        if (thickness >= 1 && thickness <= static_cast<int>(std::lround(1.2 * deg))) {
            beam_thickness.push_back(static_cast<double>(thickness));
        }
    }
    const double stem_px =
        stem_widths.empty() ? 1.0 : median(std::vector<double>(stem_widths));
    // 只去掉下限 clamp（保留 1px AA floor）；上限仍用 stem_width_max_deg，避免清晰谱
    adaptive.stem_width_deg =
        std::min(options.stem_width_max_deg, std::max(1.0 / deg, stem_px / deg));
    if (spacings.size() >= 2) {
        std::min(options.stem_width_max_deg, std::max(1.0 / deg, stem_px / deg));
        const double median_spacing = median(std::vector<double>(spacings));
        adaptive.min_width_px =
            std::max(2, std::min(min_width_default,
                                 static_cast<int>(std::lround(0.5 * median_spacing))));
        // 实测 stem 间距自适应最大成对间距：密排/宽小节下 2.0deg 会拒掉真实相邻 stem。
        adaptive.max_pair_gap_px =
            std::max(adaptive.max_pair_gap_px, 1.5 * median_spacing);
    }
    if (beam_thickness.size() >= 4) {
        const double thickness_px = median(std::vector<double>(beam_thickness));
        const double thickness_deg = thickness_px / deg;
        adaptive.thickness_min_px =
            std::max(1.0, std::min(options.thickness_min_deg, 0.5 * thickness_deg) * deg);
        adaptive.thickness_max_px =
            std::max(adaptive.thickness_min_px,
                     std::max(options.thickness_max_deg, 1.1 * thickness_deg) * deg);
        adaptive.ratio_max =
            std::max(options.thickness_max_ratio,
                     (1.5 * thickness_deg) / std::max(1e-6, adaptive.stem_width_deg));
        // slope_tol 是上下边斜率差（ratio）；厚梁/JPEG AA 边缘会变大，按实测梁厚/薄梁归一。
        adaptive.slope_tol =
            options.slope_tol * std::max(1.0, thickness_px / std::max(1.0, 0.18 * deg));
    } else if (beam_thickness.size() >= 2) {
        // M-81：厚梁样本少（密 16 分/两音梁）时也允许 ratio 自适应；薄梁（<=0.35deg）
        // 保持原 ratio，避免 P/hanabi 变化。
        const double thickness_px = median(std::vector<double>(beam_thickness));
        const double thickness_deg = thickness_px / deg;
        if (thickness_deg > 0.35) {
            adaptive.ratio_max =
                std::max(options.thickness_max_ratio,
                         std::min(10.0, (1.5 * thickness_deg) /
                                             std::max(1e-6, adaptive.stem_width_deg)));
        }
    }
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr,
                     "[beam] deg=%.1f stems=%zu samples=%zu stem_px=%.1f -> min_px=%.1f "
                     "max_px=%.1f stem_deg=%.3f ratio_max=%.2f slope=%.3f min_width=%d\n",
                     deg, stems.size(), beam_thickness.size(), stem_px, adaptive.thickness_min_px,
                     adaptive.thickness_max_px, adaptive.stem_width_deg, adaptive.ratio_max,
                     adaptive.slope_tol, adaptive.min_width_px);
        std::fprintf(stderr,
                     "[beam-rej] pairs=%d up=%d gap=%d columns=%d width=%d thickness=%d "
                     "slope=%d ratio=%d\n",
                     adaptive.pairs_seen, adaptive.rej_pair_up, adaptive.rej_pair_gap,
                     adaptive.rej_columns, adaptive.rej_width, adaptive.rej_thickness,
                     adaptive.rej_slope, adaptive.rej_ratio);
    }
    return adaptive;
}
// M-81：两音成组梁只有 2 个真实列；用两端自由端几何补一个中点列（不造墨，只补 3 点
// 供拟合），随后仍走同一套厚度/斜率/ratio 闸，避免 P/hanabi 因候选宽松而变化。
bool build_band(std::vector<LayerColumn> columns, const cv::Mat& binary, double deg,
                const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
                double stem_width_deg, Band& out);
bool build_band_or_pair(std::vector<LayerColumn> columns, const cv::Mat& binary, double deg,
                        const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
                        double stem_width_deg, Band& out) {
    if (columns.size() == 2) {
        const LayerColumn& left = columns[0];
        const LayerColumn& right = columns[1];
        LayerColumn middle;
        middle.x = (left.x + right.x) / 2;
        middle.top = (left.top + right.top) / 2;
        middle.bottom = (left.bottom + right.bottom) / 2;
        middle.thickness = std::max(left.thickness, right.thickness);
        if (middle.thickness >= 1) {
            columns.insert(columns.begin() + 1, middle);
            ++adaptive.rej_columns_pair_filled;
        }
    }
    return build_band(std::move(columns), binary, deg, options, adaptive, stem_width_deg, out);
}
bool build_band(std::vector<LayerColumn> columns, const cv::Mat& binary, double deg,
                const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
                double stem_width_deg, Band& out) {
    if (columns.size() < 3) {
        ++adaptive.rej_columns;
        return false;
    }
    std::sort(columns.begin(), columns.end(),
              [](const LayerColumn& left, const LayerColumn& right) { return left.x < right.x; });
    const int width = columns.back().x - columns.front().x + 1;
    const int min_width = adaptive.min_width_px;
    if (width < min_width) {
        ++adaptive.rej_width;
        return false;
    }
    std::vector<double> thicknesses;
    thicknesses.reserve(columns.size());
    for (const LayerColumn& column : columns) {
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
    for (const LayerColumn& column : columns) {
        if (static_cast<double>(column.thickness) < 0.6 * median_thickness ||
            static_cast<double>(column.thickness) > 1.6 * median_thickness) {
            continue;
        }
        top_points.emplace_back(static_cast<double>(column.x), static_cast<double>(column.top));
        bottom_points.emplace_back(static_cast<double>(column.x),
                                   static_cast<double>(column.bottom));
        centers.emplace_back(static_cast<double>(column.x),
                             0.5 * (static_cast<double>(column.top) +
                                    static_cast<double>(column.bottom)));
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
        std::abs(a_top - a_bottom) > adaptive.slope_tol) {
        ++adaptive.rej_slope;
        return false;
    }
    double a = 0.0;
    double b = 0.0;
    if (!fit_line(centers, a, b)) {
        return false;
    }
    const double cos_slope = 1.0 / std::sqrt(1.0 + a * a);
    const double thickness = median(filtered) * cos_slope;
    if (thickness < adaptive.thickness_min_px || thickness > adaptive.thickness_max_px) {
        ++adaptive.rej_thickness;
        return false;
    }
    // 梁厚/符干宽比按 deg 归一化：视频帧会把符干量化到 1px，用 px 当基准时同一梁在 P/V
    // 上含义不同（V 符干 2–4px）。stem_width_deg 由调用方夹在 [stem_width_min_deg,
    // stem_width_max_deg] 内，1px 量化仍保留抗锯齿下限。
    if (stem_width_deg > 0.0) {
        const double thickness_deg = thickness / deg;
        if (thickness_deg < options.thickness_min_ratio * stem_width_deg ||
            thickness_deg > adaptive.ratio_max * stem_width_deg) {
            ++adaptive.rej_ratio;
            return false;
        }
    }
    double mean = 0.0;
    for (double value : filtered) {
        mean += value;
    }
    mean /= static_cast<double>(filtered.size());
    if (mean <= 1e-9) {
        return false;
    }
    double var = 0.0;
    for (double value : filtered) {
        const double delta = value - mean;
        var += delta * delta;
    }
    if (std::sqrt(var / static_cast<double>(filtered.size())) / mean >
        options.thickness_cv_max) {
        return false;
    }
    out = Band{};
    out.columns = std::move(columns);
    out.x0 = out.columns.front().x;
    out.x1 = out.columns.back().x;
    out.width = out.x1 - out.x0 + 1;
    out.a = a;
    out.b = b;
    out.vertical_thickness = median(filtered);
    out.thickness = thickness;
    out.coverage = polygon_ink_coverage(binary, band_quad(out), options.min_column_coverage,
                                        options.min_column_fraction);
    return out.coverage >= options.min_ink_coverage;
}

void scan_pair(const cv::Mat& binary, double deg, const std::vector<Stem>& stems, int left,
               int right, const StaffSymbolOptions::Beams& options,
               BeamAdaptive& adaptive, std::vector<Band>& bands) {
    if (left < 0 || right < 0 || left == right) {
        return;
    }
    const int left_index = std::min(left, right);
    const int right_index = std::max(left, right);
    const Stem& a_stem = stems[static_cast<std::size_t>(left_index)];
    const Stem& b_stem = stems[static_cast<std::size_t>(right_index)];
    ++adaptive.pairs_seen;
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr,
                     "[pair] ax=%.0f ay=%.0f aup=%d bx=%.0f by=%.0f bup=%d dx=%.0f dy=%.0f\\n",
                     static_cast<double>(a_stem.x),
                     static_cast<double>(a_stem.up ? a_stem.y_top : a_stem.y_bottom),
                     a_stem.up ? 1 : 0, static_cast<double>(b_stem.x),
                     static_cast<double>(b_stem.up ? b_stem.y_top : b_stem.y_bottom),
                     b_stem.up ? 1 : 0, static_cast<double>(b_stem.x) - a_stem.x,
                     static_cast<double>((b_stem.up ? b_stem.y_top : b_stem.y_bottom) -
                                         (a_stem.up ? a_stem.y_top : a_stem.y_bottom)));
    }
    if (a_stem.up != b_stem.up) {
        ++adaptive.rej_pair_up;
        return;
    }
    const double dx = static_cast<double>(b_stem.x) - static_cast<double>(a_stem.x);
    // 最小成对间距也按 deg 归一化（<1px 视为同一列抗锯齿），不再写死 1.5px。
    const double min_pair_gap = std::max(1.0, options.min_pair_gap_deg * deg);
    if (std::abs(dx) < min_pair_gap || std::abs(dx) > adaptive.max_pair_gap_px) {
        ++adaptive.rej_pair_gap;
        return;
    }
    const double y_left =
        static_cast<double>(a_stem.up ? a_stem.y_top : a_stem.y_bottom);
    const double y_right =
        static_cast<double>(b_stem.up ? b_stem.y_top : b_stem.y_bottom);
    const double a = (y_right - y_left) / dx;
    const double b = y_left - a * static_cast<double>(a_stem.x);
    const int direction = a_stem.up ? 1 : -1;
    const int max_scan = std::max(2, static_cast<int>(std::lround(options.scan_max_deg * deg)));
    const int lead = std::max(1, static_cast<int>(std::lround(options.lead_in_deg * deg)));
    const int max_layer_gap =
        std::max(1, static_cast<int>(std::lround(options.max_stack_gap_deg * deg)));
    const int max_column_gap =
        std::max(2, static_cast<int>(std::lround(options.max_column_gap_deg * deg)));
    const double slope_factor = std::sqrt(1.0 + a * a);
    const double min_vertical = options.thickness_min_deg * deg * slope_factor * 0.5;
    const double max_vertical = options.thickness_max_deg * deg * slope_factor * 1.6;
    // 符干宽/deg：同一字形在 P/V 的 px 宽度不同（1px 量化），按 deg 档取值后再做梁厚比。
    const double stem_width_px =
        std::max(1.0, std::max(static_cast<double>(a_stem.box.width),
                               static_cast<double>(b_stem.box.width)));
    const double stem_width_deg = std::clamp(stem_width_px / deg, options.stem_width_min_deg,
                                             options.stem_width_max_deg);

    std::array<std::vector<LayerColumn>, 3> layer_columns;
    const int x_start = static_cast<int>(std::floor(std::min(a_stem.x, b_stem.x)));
    const int x_end = static_cast<int>(std::ceil(std::max(a_stem.x, b_stem.x)));
    for (int x = std::max(0, x_start); x <= std::min(binary.cols - 1, x_end); ++x) {
        const int start_y = static_cast<int>(std::lround(a * static_cast<double>(x) + b));
        const std::vector<YRun> runs = dark_runs_y(binary, x, start_y, direction, max_scan);
        if (runs.empty()) {
            continue;
        }
        const int first_start = direction > 0 ? runs.front().top : runs.front().bottom;
        const int first_distance = std::abs(first_start - start_y);
        if (first_distance > lead + 2) {
            continue;
        }
        int prev_end = start_y;
        int layer = 0;
        for (const YRun& run : runs) {
            if (layer >= 3) {
                break;
            }
            const int run_start = direction > 0 ? run.top : run.bottom;
            const int run_end = direction > 0 ? run.bottom : run.top;
            const int gap = std::abs(run_start - prev_end) - 1;
            if (layer > 0 && gap > max_layer_gap) {
                break;
            }
            const int thickness = std::abs(run.bottom - run.top) + 1;
            if (thickness < min_vertical) {
                // 谱线/抗锯齿细线不是梁层；跳过它，继续向符头方向找下一段。
                continue;
            }
            if (thickness > max_vertical) {
                if (layer == 0) {
                    layer = -1;
                }
                break;
            }
            layer_columns[static_cast<std::size_t>(layer)].push_back(
                LayerColumn{x, run.top, run.bottom, thickness});
            prev_end = run_end;
            ++layer;
        }
    }

    for (std::vector<LayerColumn>& columns : layer_columns) {
        if (columns.size() < 3) {
            continue;
        }
        std::sort(columns.begin(), columns.end(), [](const LayerColumn& left_column,
                                                     const LayerColumn& right_column) {
            return left_column.x < right_column.x;
        });
        std::vector<LayerColumn> group;
        for (const LayerColumn& column : columns) {
            if (!group.empty() && column.x - group.back().x > max_column_gap) {
                Band band;
                if (build_band_or_pair(group, binary, deg, options, adaptive, stem_width_deg, band)) {
                    band.sources = {left_index, right_index};
                    bands.push_back(std::move(band));
                }
                group.clear();
            }
            group.push_back(column);
        }
        Band band;
        if (build_band_or_pair(group, binary, deg, options, adaptive, stem_width_deg, band)) {
            band.sources = {left_index, right_index};
            bands.push_back(std::move(band));
        }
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
    // M-81：容差同时受层间距限制。0.75×vertical_thickness 在 V 厚梁/密 16 分时
    // 会把上下相邻两层梁当成同一条带合并（stay 的“层少”根因）；用 0.35×deg 封顶，
    // 清晰谱（P/hanabi）vertical_thickness 小，仍走原值。
    const double tolerance =
        std::min(0.75 * std::max(left.vertical_thickness, right.vertical_thickness),
                 0.35 * deg);
    return std::abs(left_y - right_y) <= tolerance;
}

void merge_bands(std::vector<Band>& bands, const cv::Mat& binary, double deg,
                 const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
                 double stem_width_deg) {
    const int max_column_gap =
        std::max(2, static_cast<int>(std::lround(options.max_column_gap_deg * deg)));
    std::vector<Band> merged;
    for (Band& band : bands) {
        bool joined = false;
        for (Band& target : merged) {
            if (!same_band(target, band, max_column_gap, deg)) {
                continue;
            }
            std::vector<LayerColumn> columns = target.columns;
            columns.insert(columns.end(), band.columns.begin(), band.columns.end());
            std::vector<int> sources = target.sources;
            sources.insert(sources.end(), band.sources.begin(), band.sources.end());
            Band candidate;
            if (build_band(std::move(columns), binary, deg, options, adaptive, stem_width_deg, candidate)) {
                candidate.sources = std::move(sources);
                target = std::move(candidate);
                joined = true;
            }
            break;
        }
        if (!joined) {
            merged.push_back(std::move(band));
        }
    }
    bands = std::move(merged);
}

void assign_stems(std::vector<Band>& bands, const std::vector<Stem>& stems,
                  const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
                  double deg) {
    const double attach_tol = options.attach_tol_deg * deg;
    const double attach_band = options.attach_band_deg * deg;
    for (Band& band : bands) {
        for (std::size_t index = 0; index < stems.size(); ++index) {
            const Stem& stem = stems[index];
            if (static_cast<double>(stem.x) < static_cast<double>(band.x0) - attach_tol ||
                static_cast<double>(stem.x) > static_cast<double>(band.x1) + attach_tol) {
                continue;
            }
            const bool source =
                std::find(band.sources.begin(), band.sources.end(), static_cast<int>(index)) !=
                band.sources.end();
            const double free_y =
                static_cast<double>(stem.up ? stem.y_top : stem.y_bottom);
            if (source ||
                std::abs(free_y - (band.a * static_cast<double>(stem.x) + band.b)) <=
                    attach_band) {
                band.stems.push_back(static_cast<int>(index));
            }
        }
    }
    bands.erase(std::remove_if(bands.begin(), bands.end(),
                               [](const Band& band) { return band.stems.empty(); }),
                bands.end());
    // M-79 assign 诊断：band 覆盖 1 个 stem 最终只会成 flag；2+ 才可能成 beam。
    for (const Band& band : bands) {
        if (band.stems.size() == 1) {
            ++adaptive.rej_assign_single;
        } else if (band.stems.size() >= 2) {
            ++adaptive.rej_assign_multi;
        }
    }
}

}  // namespace

void detect_beams(const cv::Mat& binary, double deg, std::vector<Stem>& stems,
                  const StaffSymbolOptions::Beams& options, std::vector<BeamMark>& beams) {
    beams.clear();
    if (binary.empty() || deg <= 0.0 || stems.empty()) {
        for (Stem& stem : stems) {
            stem.beam_layers = 0;
        }
        return;
    }
    for (Stem& stem : stems) {
        stem.beam_layers = 0;
    }

    std::vector<int> order(stems.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
        order[index] = static_cast<int>(index);
    }
    std::sort(order.begin(), order.end(), [&stems](int left, int right) {
        if (stems[static_cast<std::size_t>(left)].x != stems[static_cast<std::size_t>(right)].x) {
            return stems[static_cast<std::size_t>(left)].x <
                   stems[static_cast<std::size_t>(right)].x;
        }
        return left < right;
    });

    BeamAdaptive adaptive = measure_beam_adaptive(binary, deg, stems, options);
    std::vector<Band> bands;
    for (std::size_t index = 0; index + 1 < order.size(); ++index) {
        scan_pair(binary, deg, stems, order[index], order[index + 1], options, adaptive, bands);
    }
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr,
                     "[beam-early-rej] pairs=%d up=%d gap=%d columns=%d width=%d thickness=%d "
                     "slope=%d ratio=%d bands=%zu\\n",
                     adaptive.pairs_seen, adaptive.rej_pair_up, adaptive.rej_pair_gap,
                     adaptive.rej_columns, adaptive.rej_width, adaptive.rej_thickness,
                     adaptive.rej_slope, adaptive.rej_ratio, bands.size());
    }
    if (bands.empty()) {
        return;
    }
    // 合并相邻梁带时没有单独符干样本：用 2px 抗锯齿下限折算成 deg，再夹到符干宽档。
    const double merge_stem_width_deg =
        std::clamp(2.0 / deg, options.stem_width_min_deg, options.stem_width_max_deg);
    merge_bands(bands, binary, deg, options, adaptive, merge_stem_width_deg);
    assign_stems(bands, stems, options, adaptive, deg);
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr,
                     "[beam-rej] pairs=%d up=%d gap=%d columns=%d width=%d thickness=%d "
                     "slope=%d ratio=%d bands=%zu\n",
                     adaptive.pairs_seen, adaptive.rej_pair_up, adaptive.rej_pair_gap,
                     adaptive.rej_columns, adaptive.rej_width, adaptive.rej_thickness,
                     adaptive.rej_slope, adaptive.rej_ratio, bands.size());
        std::fprintf(stderr,
                     "[beam-layer] stems_sum=%d bands_sum=%d skipped_width=%d max_break=%d\\n",
                     adaptive.stems_layers_sum, adaptive.band_layers_sum,
                     adaptive.layer_skipped_width, adaptive.layer_max_break);
        std::fprintf(stderr, "[beam-assign] single=%d multi=%d\n", adaptive.rej_assign_single,
                     adaptive.rej_assign_multi);
    }
    if (bands.empty()) {
        return;
    }

    std::vector<int> band_layer(bands.size(), 0);
    for (std::size_t index = 0; index < stems.size(); ++index) {
        Stem& stem = stems[index];
        const double free_y = static_cast<double>(stem.up ? stem.y_top : stem.y_bottom);
        std::vector<std::pair<double, std::size_t>> assigned;
        for (std::size_t band_index = 0; band_index < bands.size(); ++band_index) {
            const Band& band = bands[band_index];
            if (std::find(band.stems.begin(), band.stems.end(), static_cast<int>(index)) ==
                band.stems.end()) {
                continue;
            }
            assigned.emplace_back(
                std::abs(free_y - (band.a * static_cast<double>(stem.x) + band.b)),
                band_index);
        }
        if (assigned.empty()) {
            continue;
        }
        std::sort(assigned.begin(), assigned.end());
        std::vector<double> thicknesses;
        for (const auto& entry : assigned) {
            thicknesses.push_back(bands[entry.second].thickness);
        }
        const double median_thickness = median(thicknesses);
        int layers = 0;
        bool unknown = false;
        for (const auto& entry : assigned) {
            const Band& band = bands[entry.second];
            if (median_thickness > 0.0 &&
                std::abs(band.thickness - median_thickness) >
                    options.thickness_layer_tolerance * median_thickness) {
                continue;
            }
            const int width_limit =
                layers == 0
                    ? static_cast<int>(std::lround(options.min_width_deg * deg))
                    : static_cast<int>(std::lround(options.min_layer_width_deg * deg));
            if (band.width < width_limit) {
                if (layers == 0) {
                    unknown = true;
                } else {
                    ++adaptive.layer_skipped_width;
                }
                continue;
            }
            ++layers;
            if (band_layer[entry.second] == 0) {
                band_layer[entry.second] = layers;
            } else {
                band_layer[entry.second] = std::min(band_layer[entry.second], layers);
            }
            if (layers > options.max_layers) {
                ++adaptive.layer_max_break;
                unknown = true;
                break;
            }
        }
        stem.beam_layers = unknown ? -1 : layers;
        adaptive.stems_layers_sum += layers;
        if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
            std::fprintf(stderr, "[stem] x=%.0f y=%.0f layers=%d unknown=%d bands=%zu\\n",
                         static_cast<double>(stem.x), static_cast<double>(stem.up ? stem.y_top : stem.y_bottom),
                         layers, unknown ? 1 : 0, assigned.size());
        }
    }

    for (std::size_t band_index = 0; band_index < bands.size(); ++band_index) {
        const Band& band = bands[band_index];
        if (band.stems.empty()) {
            continue;
        }
        BeamMark mark;
        mark.quad = band_quad(band);
        mark.layer = band_layer[band_index] > 0 ? band_layer[band_index] : 1;
        if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
            std::fprintf(stderr,
                         "[band] idx=%zu x0=%d x1=%d w=%d th=%.1f vt=%.1f layer=%d stems=%zu\\n",
                         band_index, band.x0, band.x1, band.width,
                         band.thickness, band.vertical_thickness, mark.layer, band.stems.size());
        }
        adaptive.band_layers_sum += mark.layer;
        mark.stems = band.stems;
        std::sort(mark.stems.begin(), mark.stems.end());
        beams.push_back(std::move(mark));
    }
    std::sort(beams.begin(), beams.end(), [](const BeamMark& left, const BeamMark& right) {
        if (left.quad[0].x != right.quad[0].x) {
            return left.quad[0].x < right.quad[0].x;
        }
        return left.quad[0].y < right.quad[0].y;
    });
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr, "[beam-layer] stems_sum=%d bands_sum=%d skipped_width=%d max_break=%d\\n",
                     adaptive.stems_layers_sum, adaptive.band_layers_sum,
                     adaptive.layer_skipped_width, adaptive.layer_max_break);
    }
}

}  // namespace aiaomr::measure::detail::staff
