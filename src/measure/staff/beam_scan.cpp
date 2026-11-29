#include "beam_scan.hpp"

#include "beam_geometry.hpp"
#include "staff_common.hpp"

#include <algorithm>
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

bool build_band(std::vector<LayerColumn> columns, const cv::Mat& binary, double deg,
                const StaffSymbolOptions::Beams& options, double stem_width_deg, Band& out) {
    if (columns.size() < 3) {
        return false;
    }
    std::sort(columns.begin(), columns.end(),
              [](const LayerColumn& left, const LayerColumn& right) { return left.x < right.x; });
    const int width = columns.back().x - columns.front().x + 1;
    const int min_width =
        std::max(2, static_cast<int>(std::lround(options.min_layer_width_deg * deg)));
    if (width < min_width) {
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
        std::abs(a_top - a_bottom) > options.slope_tol) {
        return false;
    }
    double a = 0.0;
    double b = 0.0;
    if (!fit_line(centers, a, b)) {
        return false;
    }
    const double cos_slope = 1.0 / std::sqrt(1.0 + a * a);
    const double thickness = median(filtered) * cos_slope;
    if (thickness < options.thickness_min_deg * deg ||
        thickness > options.thickness_max_deg * deg) {
        return false;
    }
    // 梁厚/符干宽比按 deg 归一化：视频帧会把符干量化到 1px，用 px 当基准时同一梁在 P/V
    // 上含义不同（V 符干 2–4px）。stem_width_deg 由调用方夹在 [stem_width_min_deg,
    // stem_width_max_deg] 内，1px 量化仍保留抗锯齿下限。
    if (stem_width_deg > 0.0) {
        const double thickness_deg = thickness / deg;
        if (thickness_deg < options.thickness_min_ratio * stem_width_deg ||
            thickness_deg > options.thickness_max_ratio * stem_width_deg) {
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
               int right, const StaffSymbolOptions::Beams& options, std::vector<Band>& bands) {
    if (left < 0 || right < 0 || left == right) {
        return;
    }
    const int left_index = std::min(left, right);
    const int right_index = std::max(left, right);
    const Stem& a_stem = stems[static_cast<std::size_t>(left_index)];
    const Stem& b_stem = stems[static_cast<std::size_t>(right_index)];
    if (a_stem.up != b_stem.up) {
        return;
    }
    const double dx = static_cast<double>(b_stem.x) - static_cast<double>(a_stem.x);
    // 最小成对间距也按 deg 归一化（<1px 视为同一列抗锯齿），不再写死 1.5px。
    const double min_pair_gap = std::max(1.0, options.min_pair_gap_deg * deg);
    if (std::abs(dx) < min_pair_gap || std::abs(dx) > options.max_pair_gap_deg * deg) {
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
                if (build_band(group, binary, deg, options, stem_width_deg, band)) {
                    band.sources = {left_index, right_index};
                    bands.push_back(std::move(band));
                }
                group.clear();
            }
            group.push_back(column);
        }
        Band band;
        if (build_band(group, binary, deg, options, stem_width_deg, band)) {
            band.sources = {left_index, right_index};
            bands.push_back(std::move(band));
        }
    }
}

bool same_band(const Band& left, const Band& right, int max_column_gap) {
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
        0.75 * std::max(left.vertical_thickness, right.vertical_thickness);
    return std::abs(left_y - right_y) <= tolerance;
}

void merge_bands(std::vector<Band>& bands, const cv::Mat& binary, double deg,
                 const StaffSymbolOptions::Beams& options, double stem_width_deg) {
    const int max_column_gap =
        std::max(2, static_cast<int>(std::lround(options.max_column_gap_deg * deg)));
    std::vector<Band> merged;
    for (Band& band : bands) {
        bool joined = false;
        for (Band& target : merged) {
            if (!same_band(target, band, max_column_gap)) {
                continue;
            }
            std::vector<LayerColumn> columns = target.columns;
            columns.insert(columns.end(), band.columns.begin(), band.columns.end());
            std::vector<int> sources = target.sources;
            sources.insert(sources.end(), band.sources.begin(), band.sources.end());
            Band candidate;
            if (build_band(std::move(columns), binary, deg, options, stem_width_deg, candidate)) {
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
                  const StaffSymbolOptions::Beams& options, double deg) {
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

    std::vector<Band> bands;
    for (std::size_t index = 0; index + 1 < order.size(); ++index) {
        scan_pair(binary, deg, stems, order[index], order[index + 1], options, bands);
    }
    if (bands.empty()) {
        return;
    }
    // 合并相邻梁带时没有单独符干样本：用 2px 抗锯齿下限折算成 deg，再夹到符干宽档。
    const double merge_stem_width_deg =
        std::clamp(2.0 / deg, options.stem_width_min_deg, options.stem_width_max_deg);
    merge_bands(bands, binary, deg, options, merge_stem_width_deg);
    assign_stems(bands, stems, options, deg);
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
                unknown = true;
                break;
            }
        }
        stem.beam_layers = unknown ? -1 : layers;
    }

    for (std::size_t band_index = 0; band_index < bands.size(); ++band_index) {
        const Band& band = bands[band_index];
        if (band.stems.empty()) {
            continue;
        }
        BeamMark mark;
        mark.quad = band_quad(band);
        mark.layer = band_layer[band_index] > 0 ? band_layer[band_index] : 1;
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
}

}  // namespace aiaomr::measure::detail::staff
