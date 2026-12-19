#include "beam_scan.hpp"

#include "internal.hpp"

#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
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

// 在梁带中线处取垂直灰度剖面，数「暗—亮—暗」的峰数。二值图上粘连的双梁
// 在灰度上仍保留 1px 左右的浅谷，这是唯一能把「厚单梁」和「粘连双梁」分开的证据。
int profile_at(const cv::Mat& ink, const beam::Band& band, double x) {
    if (ink.empty() || ink.type() != CV_32F || ink.rows <= 0 || ink.cols <= 0) {
        return 0;
    }
    const int column = std::clamp(static_cast<int>(std::lround(x)), 0, ink.cols - 1);
    const double center = band.a * x + band.b;
    const int half = static_cast<int>(std::ceil(0.5 * band.vertical_thickness));
    const int y0 = std::max(0, static_cast<int>(std::floor(center)) - half - 1);
    const int y1 = std::min(ink.rows, static_cast<int>(std::ceil(center)) + half + 2);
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

// 符干本身会从梁带一直向下延伸，正好填掉两根梁线之间的浅谷；取带内几个
// 避开符干的列采样，取峰数最大值。
int gray_profile_layers(const cv::Mat& ink, const beam::Band& band, const std::vector<Stem>& stems,
                        double deg) {
    if (ink.empty() || band.width <= 0) {
        return 0;
    }
    int best = 0;
    for (const double fraction : {0.5, 0.3, 0.7, 0.15, 0.85}) {
        const double x = static_cast<double>(band.x0) + fraction * band.width;
        bool near_stem = false;
        for (const int index : band.stems) {
            if (index >= 0 && static_cast<std::size_t>(index) < stems.size() &&
                std::abs(static_cast<double>(stems[static_cast<std::size_t>(index)].x) - x) <=
                    0.25 * deg) {
                near_stem = true;
                break;
            }
        }
        if (near_stem) {
            continue;
        }
        best = std::max(best, profile_at(ink, band, x));
    }
    return best;
}

} // namespace

void detect_beams(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                  std::vector<Stem>& stems, const StaffSymbolOptions::Beams& options,
                  std::vector<BeamMark>& beams) {
    detect_beams(binary, cv::Mat(), deg, staff_lines, stems, options, beams);
}

void detect_beams(const cv::Mat& binary, const cv::Mat& ink_float, double deg,
                  const std::vector<float>& staff_lines, std::vector<Stem>& stems,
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

    beam::BeamAdaptive adaptive = beam::measure_beam_adaptive(binary, deg, stems, options);
    std::vector<beam::Band> bands;
    for (std::size_t index = 0; index + 1 < order.size(); ++index) {
        // 同一列可能被拆成两根符干（上和下各一段）：它们不能当“一对”，跨过去找下一根不同 x 的
        // 符干，否则相邻配对永远配到同 x 的那根，右侧的真实梁（如 yuai M44 的 16 分）配不上。
        std::size_t next = index + 1;
        while (next < order.size() && stems[static_cast<std::size_t>(order[next])].x -
                                              stems[static_cast<std::size_t>(order[index])].x <=
                                          0.0f) {
            ++next;
        }
        if (next >= order.size()) {
            continue;
        }
        beam::scan_pair(binary, deg, staff_lines, stems, order[index], order[next], options,
                        adaptive, bands);
    }
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr,
                     "[beam-early-rej] pairs=%d up=%d gap=%d columns=%d width=%d thickness=%d "
                     "over=%d slope=%d ratio=%d bands=%zu\\n",
                     adaptive.pairs_seen, adaptive.rej_pair_up, adaptive.rej_pair_gap,
                     adaptive.rej_columns, adaptive.rej_width, adaptive.rej_thickness,
                     adaptive.rej_thickness_over, adaptive.rej_slope, adaptive.rej_ratio,
                     bands.size());
    }
    if (bands.empty()) {
        return;
    }
    // 合并相邻梁带时没有单独符干样本：复用 adaptive 的全格实测符干宽（全格 stem 框宽中位 /
    // deg，与 pair 一样 clamp 到 [stem_width_min_deg, stem_width_max_deg]）。不要再用固定 2px
    // 折算 deg：2px 只是 deg17 标定下的抗锯齿量级，P 归一化到 deg30 后 2/30 会低于实测符干宽，
    // 梁厚/符干宽比闸的基准会失真。
    const double merge_stem_width_deg = adaptive.stem_width_deg;
    beam::merge_bands(bands, binary, deg, options, adaptive, merge_stem_width_deg);
    beam::assign_stems(bands, stems, options, adaptive, deg);
    if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
        std::fprintf(stderr,
                     "[beam-rej] pairs=%d up=%d gap=%d columns=%d width=%d thickness=%d "
                     "over=%d slope=%d ratio=%d bands=%zu\n",
                     adaptive.pairs_seen, adaptive.rej_pair_up, adaptive.rej_pair_gap,
                     adaptive.rej_columns, adaptive.rej_width, adaptive.rej_thickness,
                     adaptive.rej_thickness_over, adaptive.rej_slope, adaptive.rej_ratio,
                     bands.size());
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
            const beam::Band& band = bands[band_index];
            if (std::find(band.stems.begin(), band.stems.end(), static_cast<int>(index)) ==
                band.stems.end()) {
                continue;
            }
            assigned.emplace_back(
                std::abs(free_y - (band.a * static_cast<double>(stem.x) + band.b)), band_index);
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
            const beam::Band& band = bands[entry.second];
            if (median_thickness > 0.0 &&
                std::abs(band.thickness - median_thickness) >
                    options.thickness_layer_tolerance * median_thickness) {
                continue;
            }
            const int width_limit =
                layers == 0 ? static_cast<int>(std::lround(options.min_width_deg * deg))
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
        // 带数只反映「分离的梁线」；粘连双梁需要灰度剖面补层数。
        int profile_layers = 0;
        for (const auto& entry : assigned) {
            profile_layers = std::max(
                profile_layers, gray_profile_layers(ink_float, bands[entry.second], stems, deg));
        }
        if (!unknown && profile_layers > layers) {
            layers = std::min(profile_layers, options.max_layers);
        }
        stem.beam_layers = unknown ? -1 : layers;
        adaptive.stems_layers_sum += layers;
        if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
            std::fprintf(stderr, "[stem] x=%.0f y=%.0f layers=%d unknown=%d bands=%zu\\n",
                         static_cast<double>(stem.x),
                         static_cast<double>(stem.up ? stem.y_top : stem.y_bottom), layers,
                         unknown ? 1 : 0, assigned.size());
        }
    }

    for (std::size_t band_index = 0; band_index < bands.size(); ++band_index) {
        const beam::Band& band = bands[band_index];
        if (band.stems.empty()) {
            continue;
        }
        BeamMark mark;
        mark.quad = beam::band_quad(band);
        mark.layer = band_layer[band_index] > 0 ? band_layer[band_index] : 1;
        if (std::getenv("AIAOMR_DEBUG_BEAM") != nullptr) {
            std::fprintf(stderr,
                         "[band] idx=%zu x0=%d x1=%d w=%d th=%.1f vt=%.1f layer=%d stems=%zu\\n",
                         band_index, band.x0, band.x1, band.width, band.thickness,
                         band.vertical_thickness, mark.layer, band.stems.size());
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
        std::fprintf(stderr,
                     "[beam-layer] stems_sum=%d bands_sum=%d skipped_width=%d max_break=%d\\n",
                     adaptive.stems_layers_sum, adaptive.band_layers_sum,
                     adaptive.layer_skipped_width, adaptive.layer_max_break);
    }
}

} // namespace aiaomr::measure::detail::staff
