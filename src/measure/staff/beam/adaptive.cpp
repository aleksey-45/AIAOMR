#include "internal.hpp"

#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace aiaomr::measure::detail::staff {
namespace beam {
namespace {

// 梁厚实测样本会被同格里的谱线/碎片污染：非梁的相邻 stem 对在自由端高度上量到的是 1–2px
// 谱线，样本数往往比真梁还多（yuai cell32 样本 2,2,2,2,13,2,13，中位数=2 把厚梁估成 0.1deg，
// 梁厚/符干宽比闸随即拒掉真实横梁）。取上四分位：真梁是最厚的有效样本，单块异常最多影响一档。
double thickness_upper_quantile(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t index = std::min(values.size() - 1, values.size() * 3 / 4);
    return values[index];
}

} // namespace

BeamAdaptive measure_beam_adaptive(const cv::Mat& binary, double deg,
                                   const std::vector<Stem>& stems,
                                   const StaffSymbolOptions::Beams& options) {
    BeamAdaptive adaptive;
    const int min_width_default =
        std::max(2, static_cast<int>(std::lround(options.min_layer_width_deg * deg)));
    adaptive.min_width_px = min_width_default;
    adaptive.max_pair_gap_px = options.max_pair_gap_deg * deg;
    adaptive.thickness_min_px = std::max(1.0, options.thickness_min_deg * deg);
    adaptive.thickness_max_px =
        std::max(adaptive.thickness_min_px, options.thickness_max_deg * deg);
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
        const int x =
            std::clamp(static_cast<int>(std::lround(0.5 * (static_cast<double>(a.x) + b.x))), 0,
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
    const double stem_px = stem_widths.empty() ? 1.0 : median(std::vector<double>(stem_widths));
    // 只去掉下限 clamp（保留 1px AA floor）；上限仍用 stem_width_max_deg，避免清晰谱
    adaptive.stem_width_deg =
        std::min(options.stem_width_max_deg, std::max(1.0 / deg, stem_px / deg));
    if (spacings.size() >= 2) {
        const double median_spacing = median(std::vector<double>(spacings));
        adaptive.min_width_px = std::max(
            2, std::min(min_width_default, static_cast<int>(std::lround(0.5 * median_spacing))));
        // 实测 stem 间距自适应最大成对间距：密排/宽小节下 2.0deg 会拒掉真实相邻 stem。
        adaptive.max_pair_gap_px = std::max(adaptive.max_pair_gap_px, 1.5 * median_spacing);
    }
    if (beam_thickness.size() >= 4) {
        const double thickness_px = thickness_upper_quantile(beam_thickness);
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
        const double thickness_px = thickness_upper_quantile(beam_thickness);
        const double thickness_deg = thickness_px / deg;
        if (thickness_deg > 0.35) {
            adaptive.ratio_max = std::max(
                options.thickness_max_ratio,
                std::min(10.0, (1.5 * thickness_deg) / std::max(1e-6, adaptive.stem_width_deg)));
        }
    }
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::string samples_text;
        for (const double sample : beam_thickness) {
            samples_text += " " + std::to_string(sample);
        }
        std::fprintf(stderr, "[beam-samples]%s\n", samples_text.c_str());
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

} // namespace beam
} // namespace aiaomr::measure::detail::staff
