#include "internal.hpp"

#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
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

BeamThresholds measure_beam_adaptive(const cv::Mat& binary, double deg,
                                     const std::vector<Stem>& stems,
                                     const StaffSymbolOptions::Beams& options) {
    BeamThresholds thresholds;
    const int min_width_default =
        std::max(2, static_cast<int>(std::lround(options.min_layer_width_deg * deg)));
    thresholds.min_width_px = min_width_default;
    thresholds.max_pair_gap_px = options.max_pair_gap_deg * deg;
    thresholds.thickness_min_px = std::max(1.0, options.thickness_min_deg * deg);
    thresholds.thickness_max_px =
        std::max(thresholds.thickness_min_px, options.thickness_max_deg * deg);
    thresholds.stem_width_deg = std::max(options.stem_width_min_deg, 0.0);
    thresholds.slope_tol = options.slope_tol;
    if (deg <= 0.0 || stems.empty() || binary.empty()) {
        return thresholds;
    }
    // stem 宽中位（px）：只用实际框宽（下端保留 max(1, ...) 的 1px AA 保护），不再 clamp 到 2px。
    // 按 x 排序一次，供相邻 stem 间距与梁厚采样共用。
    std::vector<double> stem_widths;
    stem_widths.reserve(stems.size());
    for (const Stem& stem : stems) {
        stem_widths.push_back(static_cast<double>(std::max(1, stem.box.width)));
    }
    std::vector<int> x_order(stems.size());
    std::iota(x_order.begin(), x_order.end(), 0);
    std::sort(x_order.begin(), x_order.end(), [&stems](int a, int b) {
        return stems[static_cast<std::size_t>(a)].x < stems[static_cast<std::size_t>(b)].x;
    });
    // 相邻 stem 间距与梁厚实测共用一趟相邻扫描：间距取 dx > 0.5；梁厚取中点附近竖直暗 run。
    std::vector<double> spacings;
    std::vector<double> beam_thickness;
    for (std::size_t k = 0; k + 1 < x_order.size(); ++k) {
        const Stem& a = stems[static_cast<std::size_t>(x_order[k])];
        const Stem& b = stems[static_cast<std::size_t>(x_order[k + 1])];
        const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
        if (dx > 0.5) {
            spacings.push_back(dx);
        }
        if (a.up != b.up || dx <= 1.0 || dx > 12.0 * deg) {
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
    // 与 pair 同语义：框宽中位 / deg 夹到 [stem_width_min_deg, stem_width_max_deg]（deg>0 已由
    // 上方早退保证）。1px AA 下限自带：stem_px>=1px，旧式 min(max, max(1/deg, stem_px/deg)) 里
    // 的 1/deg 下限已被 stem_px/deg 包含，新式只在其上补下限 clamp。
    thresholds.stem_width_deg =
        std::clamp(stem_px / deg, options.stem_width_min_deg, options.stem_width_max_deg);
    if (spacings.size() >= 2) {
        const double median_spacing = median(std::vector<double>(spacings));
        thresholds.min_width_px = std::max(
            2, std::min(min_width_default, static_cast<int>(std::lround(0.5 * median_spacing))));
        // 实测 stem 间距自适应最大成对间距：密排/宽小节下 2.0deg 会拒掉真实相邻 stem。
        thresholds.max_pair_gap_px = std::max(thresholds.max_pair_gap_px, 1.5 * median_spacing);
    }
    if (beam_thickness.size() >= 4) {
        const double thickness_px = thickness_upper_quantile(beam_thickness);
        const double thickness_deg = thickness_px / deg;
        thresholds.thickness_min_px =
            std::max(1.0, std::min(options.thickness_min_deg, 0.5 * thickness_deg) * deg);
        thresholds.thickness_max_px =
            std::max(thresholds.thickness_min_px,
                     std::max(options.thickness_max_deg, 1.1 * thickness_deg) * deg);
        // slope_tol 是上下边斜率差（ratio）；厚梁/JPEG AA 边缘会变大，按实测梁厚/薄梁归一。
        thresholds.slope_tol =
            options.slope_tol * std::max(1.0, thickness_px / std::max(1.0, 0.18 * deg));
    }
    // 测量阶段的样本/阈值日志；拒因计数在 detect_beams 的阶段边界输出。
    if (debug_enabled()) {
        debug_log("[beam-samples]");
        for (const double sample : beam_thickness) {
            debug_log(" %.6f", sample);
        }
        debug_log("\n");
    }
    debug_log("[beam] deg=%.1f stems=%zu samples=%zu stem_px=%.1f -> min_px=%.1f "
              "max_px=%.1f stem_deg=%.3f slope=%.3f min_width=%d\n",
              deg, stems.size(), beam_thickness.size(), stem_px, thresholds.thickness_min_px,
              thresholds.thickness_max_px, thresholds.stem_width_deg, thresholds.slope_tol,
              thresholds.min_width_px);
    return thresholds;
}

} // namespace beam
} // namespace aiaomr::measure::detail::staff
