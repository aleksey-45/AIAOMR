#include "internal.hpp"

#include "beam_geometry.hpp"
#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <tuple>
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

namespace {

// 谱线竖向光栅在二值图里约 1–2px；梁与谱线贴在一起时 dark_runs_y 会把这段并进 run，
// 厚度多出 1–2px 而被过厚闸拒。这里只从 run 两端剥掉谱线行，不擦图、不改其它列。
constexpr double kStaffLineEdgeTolPx = 1.0;
// 救援只在谱线光栅可测时启用；允许上限按实测线厚缩放，而不是固定 2px。

struct EdgeTrim {
    bool changed{false};
    int max_rows_cut{0};
};

EdgeTrim trim_staff_line_edges(std::vector<LayerColumn>& columns,
                               const std::vector<float>& staff_lines) {
    EdgeTrim result;
    if (staff_lines.empty()) {
        return result;
    }
    for (LayerColumn& column : columns) {
        int top = column.top;
        int bottom = column.bottom;
        while (top <= bottom && is_staff_line_row(top, staff_lines, kStaffLineEdgeTolPx)) {
            ++top;
        }
        while (bottom >= top && is_staff_line_row(bottom, staff_lines, kStaffLineEdgeTolPx)) {
            --bottom;
        }
        if (bottom < top) {
            // 整段都落在谱线上：不是梁，保持原判、不救援。
            return {};
        }
        result.max_rows_cut =
            std::max({result.max_rows_cut, top - column.top, column.bottom - bottom});
        if (top == column.top && bottom == column.bottom) {
            continue;
        }
        column.top = top;
        column.bottom = bottom;
        column.thickness = bottom - top + 1;
        result.changed = true;
    }
    return result;
}

// M-81：两音成组梁只有 2 个真实列；用两端自由端几何补一个中点列（不造墨，只补 3 点
// 供拟合），随后仍走同一套厚度/斜率/ratio 闸，避免 P/hanabi 因候选宽松而变化。
std::vector<LayerColumn> with_pair_middle(std::vector<LayerColumn> columns) {
    if (columns.size() != 2) {
        return columns;
    }
    const LayerColumn& left = columns[0];
    const LayerColumn& right = columns[1];
    const LayerColumn middle{(left.x + right.x) / 2, (left.top + right.top) / 2,
                             (left.bottom + right.bottom) / 2,
                             std::max(left.thickness, right.thickness)};
    if (middle.thickness >= 1) {
        columns.insert(columns.begin() + 1, middle);
    }
    return columns;
}

// 梁带闸的拒因（按 build_band 的闸顺序）；coverage/degenerate 不计诊断，thickness_over 是
// 唯一可能触发谱线剥边重试的拒因。
enum class BandReject {
    none,
    columns,
    width,
    degenerate,
    slope,
    thickness_thin,
    thickness_over,
    ratio,
    coverage
};

// 拒因 → 诊断计数（coverage 与几何退化不计；过厚同时计入厚度拒收与 over 子计数）。
void record_reject(BeamDiagnostics& diag, BandReject reject) {
    switch (reject) {
    case BandReject::columns:
        ++diag.rej_columns;
        break;
    case BandReject::width:
        ++diag.rej_width;
        break;
    case BandReject::slope:
        ++diag.rej_slope;
        break;
    case BandReject::thickness_thin:
        ++diag.rej_thickness;
        break;
    case BandReject::thickness_over:
        ++diag.rej_thickness_over;
        ++diag.rej_thickness;
        break;
    case BandReject::ratio:
        ++diag.rej_ratio;
        break;
    default:
        break;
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
        std::min(0.75 * std::max(left.vertical_thickness, right.vertical_thickness), 0.35 * deg);
    return std::abs(left_y - right_y) <= tolerance;
}

// 无副作用的梁带判定：按序过列数/宽度/厚度中位与过滤/上下边拟合与斜率/厚度/ratio/coverage
// 闸；成功返回 none 并写 out。不写计数、不补两音中点、不做谱线重试。
BandReject build_band(std::vector<LayerColumn> columns, const BeamContext& ctx,
                      double stem_width_deg, Band& out) {
    const BeamThresholds& thresholds = ctx.thresholds;
    const StaffSymbolOptions::Beams& options = ctx.options;
    if (columns.size() < 3) {
        return BandReject::columns;
    }
    std::sort(columns.begin(), columns.end(),
              [](const LayerColumn& left, const LayerColumn& right) { return left.x < right.x; });
    const int width = columns.back().x - columns.front().x + 1;
    if (width < thresholds.min_width_px) {
        return BandReject::width;
    }
    std::vector<double> thicknesses;
    thicknesses.reserve(columns.size());
    for (const LayerColumn& column : columns) {
        thicknesses.push_back(static_cast<double>(column.thickness));
    }
    const double median_thickness = median(thicknesses);
    if (median_thickness <= 0.0) {
        return BandReject::degenerate;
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
        return BandReject::degenerate;
    }
    double a_top = 0.0;
    double b_top = 0.0;
    double a_bottom = 0.0;
    double b_bottom = 0.0;
    if (!fit_line(top_points, a_top, b_top) || !fit_line(bottom_points, a_bottom, b_bottom) ||
        std::abs(a_top - a_bottom) > thresholds.slope_tol) {
        return BandReject::slope;
    }
    double a = 0.0;
    double b = 0.0;
    if (!fit_line(centers, a, b)) {
        return BandReject::degenerate;
    }
    const double cos_slope = 1.0 / std::sqrt(1.0 + a * a);
    const double thickness = median(filtered) * cos_slope;
    if (thickness < thresholds.thickness_min_px || thickness > thresholds.thickness_max_px) {
        // 过厚与过薄分开计数：只有“过厚”可能是梁与谱线竖直相邻把谱线并进 run，
        // 由 build_pair_band 决定是否剥谱线重试。
        return thickness > thresholds.thickness_max_px ? BandReject::thickness_over
                                                       : BandReject::thickness_thin;
    }
    // 梁厚/符干宽比按 deg 归一化（符干在视频帧会量化到 1–2px，用 px 当基准同一梁在 P/V 含义不同）。
    // 只卡下限：梁比符干还薄说明量到的是谱线/抗锯齿细线。上限由上面的 thickness_max_px 负责
    // （deg 归一化的绝对梁厚上限，且 thick-beam 字体实测后会自动抬高），这里再卡一次上限会把
    // V 的厚梁（0.6deg 级）按符干量化误差拒掉（yuai cell40：th=0.65deg vs 5×0.1=0.5deg）。
    if (stem_width_deg > 0.0) {
        const double thickness_deg = thickness / ctx.deg;
        if (thickness_deg < options.thickness_min_ratio * stem_width_deg) {
            debug_log("[beam-ratio] x=[%d,%d] th=%.2f th_deg=%.3f sw_deg=%.3f min=%.3f\n",
                      columns.front().x, columns.back().x, thickness, thickness_deg, stem_width_deg,
                      options.thickness_min_ratio * stem_width_deg);
            return BandReject::ratio;
        }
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
    out.coverage = polygon_ink_coverage(ctx.binary, band_quad(out));
    return out.coverage >= options.min_ink_coverage ? BandReject::none : BandReject::coverage;
}

} // namespace

bool build_pair_band(std::vector<LayerColumn> columns, BeamContext& ctx, double stem_width_deg,
                     Band& out) {
    const BandReject first = build_band(with_pair_middle(columns), ctx, stem_width_deg, out);
    record_reject(ctx.diag, first);
    // 只有“过厚”被拒的 band 才可能由谱线并入 run 解释；过薄/列数/斜率/ratio 等拒因保持原判。
    if (first != BandReject::thickness_over || ctx.staff_lines.empty()) {
        return first == BandReject::none;
    }
    std::vector<LayerColumn> trimmed = columns;
    const StaffLineThickness line = measure_staff_line_thickness_px(ctx.binary, ctx.staff_lines);
    const double max_raster = line.px > 0.0 ? std::max(2.0, 1.5 * line.px) : 2.0;
    const EdgeTrim trim = trim_staff_line_edges(trimmed, ctx.staff_lines);
    if (!trim.changed || trim.max_rows_cut > max_raster || line.px <= 0.0) {
        return false;
    }
    if (debug_enabled()) {
        std::vector<double> before;
        std::vector<double> after;
        for (std::size_t i = 0; i < columns.size(); ++i) {
            before.push_back(static_cast<double>(columns[i].thickness));
            after.push_back(static_cast<double>(trimmed[i].thickness));
        }
        debug_log("[beam-line-retry] x=[%d,%d] n=%zu th=%.2f->%.2f cut=%d line_px=%.1f "
                  "bounds=[%.2f,%.2f]\n",
                  columns.front().x, columns.back().x, columns.size(), median(before),
                  median(after), trim.max_rows_cut, line.px, ctx.thresholds.thickness_min_px,
                  ctx.thresholds.thickness_max_px);
    }
    const BandReject retry =
        build_band(with_pair_middle(std::move(trimmed)), ctx, stem_width_deg, out);
    if (retry != BandReject::none) {
        record_reject(ctx.diag, retry);
        return false;
    }
    // 第一次的过厚拒收已被本次成功覆盖，回退诊断计数，避免日志把已救回的带算成拒收。
    --ctx.diag.rej_thickness;
    --ctx.diag.rej_thickness_over;
    return true;
}

void merge_bands(std::vector<Band>& bands, BeamContext& ctx) {
    const int max_column_gap =
        std::max(2, static_cast<int>(std::lround(ctx.options.max_column_gap_deg * ctx.deg)));
    // 先按 x 排序，合并顺序只由几何决定、不依赖上游 pair 的枚举顺序；同 x 用几何/来源
    // 做次级键，保证乱序输入得到相同结果。
    std::sort(bands.begin(), bands.end(), [](const Band& left, const Band& right) {
        const double left_y = left.a * static_cast<double>(left.x0) + left.b;
        const double right_y = right.a * static_cast<double>(right.x0) + right.b;
        return std::tie(left.x0, left.x1, left_y, left.a, left.sources) <
               std::tie(right.x0, right.x1, right_y, right.a, right.sources);
    });
    // 合并相邻梁带时没有单独符干样本：复用全格实测符干宽（全格 stem 框宽中位 / deg，与 pair
    // 一样 clamp 到 [stem_width_min_deg, stem_width_max_deg]）。不要再用固定 2px 折算 deg：
    // 2px 只是 deg17 标定下的抗锯齿量级，P 归一化到 deg30 后 2/30 会低于实测符干宽，
    // 梁厚/符干宽比闸的基准会失真。
    const double stem_width_deg = ctx.thresholds.stem_width_deg;
    std::vector<Band> merged;
    merged.reserve(bands.size());
    for (Band& band : bands) {
        bool joined = false;
        // 只与 x 相邻（重叠或间隙 <= max_column_gap）的已合并带尝试，从最右（最近）往左；
        // 某个候选被 build_band 的闸拒收时继续看更左的相邻带，不再 break 丢掉后续机会。
        for (auto target = merged.rbegin(); target != merged.rend(); ++target) {
            const int x_gap = std::max(target->x0, band.x0) - std::min(target->x1, band.x1);
            if (x_gap > max_column_gap || !same_band(*target, band, max_column_gap, ctx.deg)) {
                continue;
            }
            std::vector<LayerColumn> columns = target->columns;
            columns.insert(columns.end(), band.columns.begin(), band.columns.end());
            std::vector<int> sources = target->sources;
            sources.insert(sources.end(), band.sources.begin(), band.sources.end());
            Band candidate;
            const BandReject reject =
                build_band(std::move(columns), ctx, stem_width_deg, candidate);
            record_reject(ctx.diag, reject);
            if (reject == BandReject::none) {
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

} // namespace beam
} // namespace aiaomr::measure::detail::staff
