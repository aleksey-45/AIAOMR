#include "beam_scan.hpp"

#include "internal.hpp"

#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <tuple>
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
int gray_profile_layers(const cv::Mat& ink, const beam::Band& band, const beam::BeamContext& ctx) {
    if (ink.empty() || band.width <= 0) {
        return 0;
    }
    int best = 0;
    for (const double fraction : {0.5, 0.3, 0.7, 0.15, 0.85}) {
        const double x = static_cast<double>(band.x0) + fraction * band.width;
        bool near_stem = false;
        for (const int index : band.stems) {
            if (index >= 0 && static_cast<std::size_t>(index) < ctx.stems.size() &&
                std::abs(static_cast<double>(ctx.stems[static_cast<std::size_t>(index)].x) - x) <=
                    0.25 * ctx.deg) {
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

// 相邻同向 stem 配对扫描：按 x 排序后每个 stem 找下一根不同 x 的 stem 交给 scan_pair。
void scan_stem_pairs(beam::BeamContext& ctx, std::vector<beam::Band>& bands) {
    const std::vector<Stem>& stems = ctx.stems;
    std::vector<int> order(stems.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
        order[index] = static_cast<int>(index);
    }
    // 稳定排序 + 初始下标序 = 旧版 (x, 下标) 的确定性次序。
    std::stable_sort(order.begin(), order.end(), [&stems](int left, int right) {
        return stems[static_cast<std::size_t>(left)].x < stems[static_cast<std::size_t>(right)].x;
    });
    for (std::size_t index = 0; index + 1 < order.size(); ++index) {
        // 同一列可能被拆成两根符干（上和下各一段）：它们不能当“一对”，跨过去找下一根不同 x 的
        // 符干，否则相邻配对永远配到同 x 的那根，右侧的真实梁（如 yuai M44 的 16 分）配不上。
        std::size_t next = index + 1;
        while (next < order.size() && stems[static_cast<std::size_t>(order[next])].x <=
                                          stems[static_cast<std::size_t>(order[index])].x) {
            ++next;
        }
        if (next < order.size()) {
            beam::scan_pair(ctx, order[index], order[next], bands);
        }
    }
}

// 给一根 stem 汇总其认领的 band 并计算层数：按自由端到中心线的距离排序后，用该 stem 的
// 厚度中位/层宽/最大层数数层，回写 band_layer 与诊断计数，再用灰度剖面补粘连双梁层数。
// 返回 beam_layers（未知 = -1）；无认领 band 时返回 0（不计 stems_layers_sum、不打印 [stem]）。
int assign_stem_layers(beam::BeamContext& ctx, const std::vector<beam::Band>& bands,
                       std::size_t stem_index, std::vector<int>& band_layer) {
    const Stem& stem = ctx.stems[stem_index];
    const StaffSymbolOptions::Beams& options = ctx.options;
    const double free_y = static_cast<double>(stem.up ? stem.y_top : stem.y_bottom);
    std::vector<std::pair<double, std::size_t>> assigned;
    std::vector<double> thicknesses;
    int profile_layers = 0;
    for (std::size_t band_index = 0; band_index < bands.size(); ++band_index) {
        const beam::Band& band = bands[band_index];
        if (std::find(band.stems.begin(), band.stems.end(), static_cast<int>(stem_index)) ==
            band.stems.end()) {
            continue;
        }
        assigned.emplace_back(std::abs(free_y - (band.a * static_cast<double>(stem.x) + band.b)),
                              band_index);
        thicknesses.push_back(band.thickness);
        profile_layers = std::max(profile_layers, gray_profile_layers(ctx.ink_float, band, ctx));
    }
    if (assigned.empty()) {
        return 0;
    }
    std::sort(assigned.begin(), assigned.end());
    const double median_thickness = median(thicknesses);
    int layers = 0;
    bool unknown = false;
    for (const auto& entry : assigned) {
        const beam::Band& band = bands[entry.second];
        if (median_thickness > 0.0 && std::abs(band.thickness - median_thickness) >
                                          options.thickness_layer_tolerance * median_thickness) {
            continue;
        }
        const int width_limit =
            layers == 0 ? static_cast<int>(std::lround(options.min_width_deg * ctx.deg))
                        : static_cast<int>(std::lround(options.min_layer_width_deg * ctx.deg));
        if (band.width < width_limit) {
            if (layers == 0) {
                unknown = true;
            } else {
                ++ctx.diag.layer_skipped_width;
            }
            continue;
        }
        ++layers;
        band_layer[entry.second] =
            band_layer[entry.second] == 0 ? layers : std::min(band_layer[entry.second], layers);
        if (layers > options.max_layers) {
            ++ctx.diag.layer_max_break;
            unknown = true;
            break;
        }
    }
    // 带数只反映「分离的梁线」；粘连双梁需要灰度剖面补层数。
    if (!unknown && profile_layers > layers) {
        layers = std::min(profile_layers, options.max_layers);
    }
    ctx.diag.stems_layers_sum += layers;
    beam::debug_log("[stem] x=%.0f y=%.0f layers=%d unknown=%d bands=%zu\n",
                    static_cast<double>(stem.x), free_y, layers, unknown ? 1 : 0, assigned.size());
    return unknown ? -1 : layers;
}

// 把已认领的 band 转成输出 BeamMark（quad/layer/stems），按左上角 x/y 排序。
void collect_beams(beam::BeamContext& ctx, const std::vector<beam::Band>& bands,
                   const std::vector<int>& band_layer, std::vector<BeamMark>& beams) {
    for (std::size_t band_index = 0; band_index < bands.size(); ++band_index) {
        const beam::Band& band = bands[band_index];
        if (band.stems.empty()) {
            continue;
        }
        BeamMark mark;
        mark.quad = beam::band_quad(band);
        mark.layer = band_layer[band_index] > 0 ? band_layer[band_index] : 1;
        beam::debug_log("[band] idx=%zu x0=%d x1=%d w=%d th=%.1f vt=%.1f layer=%d stems=%zu\n",
                        band_index, band.x0, band.x1, band.width, band.thickness,
                        band.vertical_thickness, mark.layer, band.stems.size());
        ctx.diag.band_layers_sum += mark.layer;
        mark.stems = band.stems;
        std::sort(mark.stems.begin(), mark.stems.end());
        beams.push_back(std::move(mark));
    }
    std::sort(beams.begin(), beams.end(), [](const BeamMark& left, const BeamMark& right) {
        return std::tie(left.quad[0].x, left.quad[0].y) <
               std::tie(right.quad[0].x, right.quad[0].y);
    });
}

// 拒因计数摘要：[beam-early-rej] 在合并/认领前，[beam-rej] 在合并/认领后。
void log_reject_counts(const char* tag, const beam::BeamDiagnostics& diag, std::size_t band_count) {
    beam::debug_log("%s pairs=%d up=%d gap=%d columns=%d width=%d thickness=%d "
                    "over=%d slope=%d ratio=%d bands=%zu\n",
                    tag, diag.pairs_seen, diag.rej_pair_up, diag.rej_pair_gap, diag.rej_columns,
                    diag.rej_width, diag.rej_thickness, diag.rej_thickness_over, diag.rej_slope,
                    diag.rej_ratio, band_count);
}

// 层计数摘要：[beam-layer] 在数层前/后各打一次。
void log_layer_counts(const beam::BeamDiagnostics& diag) {
    beam::debug_log("[beam-layer] stems_sum=%d bands_sum=%d skipped_width=%d max_break=%d\n",
                    diag.stems_layers_sum, diag.band_layers_sum, diag.layer_skipped_width,
                    diag.layer_max_break);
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
    for (Stem& stem : stems) {
        stem.beam_layers = 0;
    }
    if (binary.empty() || deg <= 0.0 || stems.empty()) {
        return;
    }

    const beam::BeamThresholds thresholds =
        beam::measure_beam_adaptive(binary, deg, stems, options);
    beam::BeamContext ctx{binary, ink_float, deg, staff_lines, stems, options, thresholds};

    std::vector<beam::Band> bands;
    scan_stem_pairs(ctx, bands);
    log_reject_counts("[beam-early-rej]", ctx.diag, bands.size());
    if (bands.empty()) {
        return;
    }
    beam::merge_bands(bands, ctx);
    beam::assign_stems(bands, ctx);
    // 合并/认领后的阶段摘要（此时层计数尚未开始）。
    log_reject_counts("[beam-rej]", ctx.diag, bands.size());
    log_layer_counts(ctx.diag);
    beam::debug_log("[beam-assign] single=%d multi=%d\n", ctx.diag.rej_assign_single,
                    ctx.diag.rej_assign_multi);
    if (bands.empty()) {
        return;
    }

    std::vector<int> band_layer(bands.size(), 0);
    for (std::size_t index = 0; index < stems.size(); ++index) {
        stems[index].beam_layers = assign_stem_layers(ctx, bands, index, band_layer);
    }
    collect_beams(ctx, bands, band_layer, beams);
    log_layer_counts(ctx.diag);
}

} // namespace aiaomr::measure::detail::staff
