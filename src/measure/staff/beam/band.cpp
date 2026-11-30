#include "internal.hpp"

#include "../beam_geometry.hpp"
#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace aiaomr::measure::detail::staff {
namespace beam {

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

// M-81：两音成组梁只有 2 个真实列；用两端自由端几何补一个中点列（不造墨，只补 3 点
// 供拟合），随后仍走同一套厚度/斜率/ratio 闸，避免 P/hanabi 因候选宽松而变化。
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
    if (std::sqrt(var / static_cast<double>(filtered.size())) / mean > options.thickness_cv_max) {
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
        std::min(0.75 * std::max(left.vertical_thickness, right.vertical_thickness), 0.35 * deg);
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
            if (build_band(std::move(columns), binary, deg, options, adaptive, stem_width_deg,
                           candidate)) {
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

} // namespace beam
} // namespace aiaomr::measure::detail::staff
