#include "internal.hpp"

#include "../staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace aiaomr::measure::detail::staff {
namespace beam {

std::vector<YRun> dark_runs_y(const cv::Mat& binary, int x, int start_y, int direction,
                              int max_scan, int max_runs) {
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
        while (scanned <= max_scan && y >= 0 && y < binary.rows && is_dark(binary, x, y)) {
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

void scan_pair(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
               const std::vector<Stem>& stems, int left, int right,
               const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
               std::vector<Band>& bands) {
    if (left < 0 || right < 0 || left == right) {
        return;
    }
    const int left_index = std::min(left, right);
    const int right_index = std::max(left, right);
    const Stem& a_stem = stems[static_cast<std::size_t>(left_index)];
    const Stem& b_stem = stems[static_cast<std::size_t>(right_index)];
    // pair 扫描的层列与层循环上限和层计数/灰度补层共用 max_layers；0 表示关闭横梁层扫描。
    const int max_layers = std::max(0, options.max_layers);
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
    if (max_layers == 0) {
        return; // 不产出候选；pairs_seen 已计数，诊断仍能显示扫过的 pair 数。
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
    const double y_left = static_cast<double>(a_stem.up ? a_stem.y_top : a_stem.y_bottom);
    const double y_right = static_cast<double>(b_stem.up ? b_stem.y_top : b_stem.y_bottom);
    const double a = (y_right - y_left) / dx;
    const double b = y_left - a * static_cast<double>(a_stem.x);
    const int direction = a_stem.up ? 1 : -1;
    const int max_scan = std::max(2, static_cast<int>(std::lround(options.scan_max_deg * deg)));
    // 每列最多取 max_runs 个暗段：默认 3 层保持旧上限 6（3 层 + 3 段余量，可跳过细线/抗锯齿）；
    // max_layers 更大时随层数扩大并保留同样 3 段余量，深层梁层也能被扫到。
    const int max_runs = std::max(6, max_layers + 3);
    const int lead = std::max(1, static_cast<int>(std::lround(options.lead_in_deg * deg)));
    const int max_layer_gap =
        std::max(1, static_cast<int>(std::lround(options.max_stack_gap_deg * deg)));
    const int max_column_gap =
        std::max(2, static_cast<int>(std::lround(options.max_column_gap_deg * deg)));
    const double slope_factor = std::sqrt(1.0 + a * a);
    // 0.5×/1.6× 只是 pair 阶段的厚度预筛松边界（留给斜率/抗锯齿）；厚度终审在 build_band 的
    // adaptive 门（thickness_min/max_px，≥4 个梁厚样本时按本页梁厚覆盖）。
    const double min_vertical = options.thickness_min_deg * deg * slope_factor * 0.5;
    const double max_vertical = options.thickness_max_deg * deg * slope_factor * 1.6;
    // 符干宽/deg：同一字形在 P/V 的 px 宽度不同（1px 量化），按 deg 档取值后再做梁厚比。
    const double stem_width_px = std::max(1.0, std::max(static_cast<double>(a_stem.box.width),
                                                        static_cast<double>(b_stem.box.width)));
    const double stem_width_deg =
        std::clamp(stem_width_px / deg, options.stem_width_min_deg, options.stem_width_max_deg);

    std::vector<std::vector<LayerColumn>> layer_columns(static_cast<std::size_t>(max_layers));
    const int x_start = static_cast<int>(std::floor(std::min(a_stem.x, b_stem.x)));
    const int x_end = static_cast<int>(std::ceil(std::max(a_stem.x, b_stem.x)));
    for (int x = std::max(0, x_start); x <= std::min(binary.cols - 1, x_end); ++x) {
        const int start_y = static_cast<int>(std::lround(a * static_cast<double>(x) + b));
        const std::vector<YRun> runs =
            dark_runs_y(binary, x, start_y, direction, max_scan, max_runs);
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
            if (layer >= max_layers) {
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
        std::sort(columns.begin(), columns.end(),
                  [](const LayerColumn& left_column, const LayerColumn& right_column) {
                      return left_column.x < right_column.x;
                  });
        std::vector<LayerColumn> group;
        for (const LayerColumn& column : columns) {
            if (!group.empty() && column.x - group.back().x > max_column_gap) {
                Band band;
                if (build_band_or_pair_staffline_retry(group, binary, deg, options, adaptive,
                                                       stem_width_deg, staff_lines, band)) {
                    band.sources = {left_index, right_index};
                    bands.push_back(std::move(band));
                }
                group.clear();
            }
            group.push_back(column);
        }
        Band band;
        if (build_band_or_pair_staffline_retry(group, binary, deg, options, adaptive,
                                               stem_width_deg, staff_lines, band)) {
            band.sources = {left_index, right_index};
            bands.push_back(std::move(band));
        }
    }
}

void assign_stems(std::vector<Band>& bands, const std::vector<Stem>& stems,
                  const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive, double deg) {
    const double attach_tol = options.attach_tol_deg * deg;
    const double attach_band = options.attach_band_deg * deg;
    // 认领规则：attach_tol 只约束非源 stem 的 x 门（还须过 attach_band 的 y 门）；源 stem 的
    // x 容差取 max(attach_tol, orphan_tol_deg) 且跳过 y 门，保证总能认领回自己的梁。
    // orphan_tol_deg（默认 0.25，已显式化）是救援容差：成对扫描的 band 若因 x0 比源符干
    // 右移 3–4px 而一个 stem 都没认领，会被当成噪声删掉；只有这种“即将被丢”的孤立 partial
    // 梁才在源符干 orphan_tol_deg 内认领，已有 stem 的带不动。
    const double orphan_tol = options.orphan_tol_deg * deg;
    for (Band& band : bands) {
        for (std::size_t index = 0; index < stems.size(); ++index) {
            const Stem& stem = stems[index];
            const bool source = std::find(band.sources.begin(), band.sources.end(),
                                          static_cast<int>(index)) != band.sources.end();
            // 梁带的 x0/x1 是“梁墨”的跨度，可能比源符干中心右移 3–4px（梁从符干右侧起画）。
            // 源符干必须始终能认领回自己的梁，否则它 layers=0，梁端那截 stub 会被当成符尾。
            const double x_tol = source ? std::max(attach_tol, orphan_tol) : attach_tol;
            if (static_cast<double>(stem.x) < static_cast<double>(band.x0) - x_tol ||
                static_cast<double>(stem.x) > static_cast<double>(band.x1) + x_tol) {
                continue;
            }
            const double free_y = static_cast<double>(stem.up ? stem.y_top : stem.y_bottom);
            if (source ||
                std::abs(free_y - (band.a * static_cast<double>(stem.x) + band.b)) <= attach_band) {
                band.stems.push_back(static_cast<int>(index));
            }
        }
        if (band.stems.empty()) {
            for (int source : band.sources) {
                if (source < 0 || source >= static_cast<int>(stems.size())) {
                    continue;
                }
                const Stem& stem = stems[static_cast<std::size_t>(source)];
                if (static_cast<double>(stem.x) >= static_cast<double>(band.x0) - orphan_tol &&
                    static_cast<double>(stem.x) <= static_cast<double>(band.x1) + orphan_tol) {
                    band.stems.push_back(source);
                }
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

} // namespace beam
} // namespace aiaomr::measure::detail::staff
