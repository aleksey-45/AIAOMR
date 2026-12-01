#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>

#include "../internal/page_ops.hpp"
#include "row_assembler.hpp"
#include "row_model.hpp"

namespace aiaomr::purify::detail {
namespace {

// 线块内容 NCC：取 band 里 staff 块（优先）或 TAB 块的行窗口，跳过谱线/TAB 弦行后算 NCC。
// 用于判定“被帧底/帧顶切半的行是否在某帧完整行里已经出现过”（同内容 → 覆盖，不重复输出）。
double line_block_ncc(const GrayImage& sample_a, const SystemBand& band_a,
                      const GrayImage& sample_b, const SystemBand& band_b, double staff_spacing,
                      bool force_tab = false) {
    if (sample_a.empty() || sample_b.empty()) {
        return -1.0;
    }
    const GrayImage a = column_sample(sample_a, 160);
    const GrayImage b = column_sample(sample_b, 160);
    if (a.empty() || b.empty()) {
        return -1.0;
    }
    const auto pick_block = [force_tab](const SystemBand& band, int offset) {
        std::vector<int> centers;
        if (force_tab) {
            centers = drop_edge_centers(band.second_line_centers);
        }
        if (centers.empty()) {
            centers = drop_edge_centers(band.first_line_centers);
        }
        if (centers.empty()) {
            centers = drop_edge_centers(band.second_line_centers);
        }
        if (centers.empty()) {
            return std::pair<int, int>{band.y0, band.y1};
        }
        return std::pair<int, int>{centers.front() + offset, centers.back() + offset};
    };
    const auto [first_begin, first_end] = pick_block(band_a, 0);
    const auto [second_begin, second_end] = pick_block(band_b, 0);
    const int pad = std::max(4, static_cast<int>(std::lround(staff_spacing * 0.25)));
    const int begin_a = std::clamp(first_begin - band_a.y0 - pad, 0, std::max(0, a.height - 1));
    const int begin_b = std::clamp(second_begin - band_b.y0 - pad, 0, std::max(0, b.height - 1));
    const int span_rows = std::max(8, static_cast<int>(std::lround(staff_spacing * 4.0)) + 2 * pad);
    const int rows = std::min({span_rows, a.height - begin_a, b.height - begin_b});
    if (rows < 8) {
        return -1.0;
    }
    const int columns = std::min(a.width, b.width);
    if (columns < 8) {
        return -1.0;
    }
    const auto is_line_row = [columns](const GrayImage& image, int y) {
        int dark = 0;
        for (int x = 0; x < columns; ++x) {
            dark += image.at(x, y) < 200 ? 1 : 0;
        }
        return dark * 100 >= columns * 35;
    };
    double sum_a = 0.0;
    double sum_b = 0.0;
    double sq_a = 0.0;
    double sq_b = 0.0;
    double cross = 0.0;
    std::size_t count = 0;
    for (int y = 0; y < rows; ++y) {
        const int upper_y = begin_a + y;
        const int lower_y = begin_b + y;
        if (is_line_row(a, upper_y) || is_line_row(b, lower_y)) {
            continue;
        }
        for (int x = 0; x < columns; ++x) {
            const double value_a = static_cast<double>(a.at(x, upper_y));
            const double value_b = static_cast<double>(b.at(x, lower_y));
            sum_a += value_a;
            sum_b += value_b;
            sq_a += value_a * value_a;
            sq_b += value_b * value_b;
            cross += value_a * value_b;
            ++count;
        }
    }
    if (count < 100) {
        return -1.0;
    }
    const double inv = 1.0 / static_cast<double>(count);
    const double mean_a = sum_a * inv;
    const double mean_b = sum_b * inv;
    const double var_a = std::max(0.0, sq_a * inv - mean_a * mean_a);
    const double var_b = std::max(0.0, sq_b * inv - mean_b * mean_b);
    if (var_a < 1e-6 || var_b < 1e-6) {
        return -1.0;
    }
    return (cross * inv - mean_a * mean_b) / std::sqrt(var_a * var_b);
}
} // namespace

// 两条竖线序列的 x 对齐得分：a 的每条线能在 b 的 ±3px 内找到对应（Jaccard 近似）。
double barline_x_match_score(const std::vector<int>& a, const std::vector<int>& b) {
    if (a.size() < 2 || b.empty()) {
        return 0.0;
    }
    std::size_t matched = 0;
    for (const int center : a) {
        for (const int other : b) {
            if (std::abs(center - other) <= 3) {
                ++matched;
                break;
            }
        }
    }
    return static_cast<double>(matched) / static_cast<double>(a.size());
}

void RowAssembler::coverage() {
    // ---- Phase 3：完整行权威 + 覆盖证据（权威优先：覆盖即结案，不进入配对）----
    // 证据冲突裁决（通用规则，不按 unit/frame）：
    //   - 若 partial 与**按内容顺序紧邻的下一帧**的互补半行能通过线数/弦距/行高/竖线校验，
    //     说明它是被切半的真实行 → 结构互补证据优先，不适用覆盖证明（跨页面重复乐句的线块/
    //     号行相似会造成假覆盖；stitch_truth 交叉验证：这类对被标注为 merged 而非 duplicate）。
    //   - 否则用覆盖证明（线块 NCC + 号行 NCC + 竖线 x 对齐）判 covered。
    const double coverage_min_overlap = effective_min_overlap(options.min_overlap);
    (void)coverage_min_overlap;
    frame_order.clear();
    if (partial_total > 0) {
        frame_order = estimate_frame_order(images, effective_min_overlap(options.min_overlap));
    }
    std::vector<std::vector<int>> overlap_graph;
    graph_dist.clear();
    if (!frame_order.empty()) {
        overlap_graph = build_overlap_graph(frames, frame_order);
        graph_dist = graph_distances(overlap_graph);
    }
    std::vector<bool> has_complement(partial_total, false);
    // 完整行信息按 (frame, band) 建索引：避免 partial×complete 循环里每次线性扫描
    // complete_fragments 并复制含 string/vector 的 FragmentInfo。
    std::map<std::pair<std::size_t, std::size_t>, const FragmentInfo*> complete_by_ref;
    for (const FragmentInfo& info : complete_fragments) {
        complete_by_ref.emplace(std::make_pair(info.frame, info.band), &info);
    }
    for (std::size_t bottom_index = 0; bottom_index < bottom_fragments.size(); ++bottom_index) {
        const RowRef& bottom = bottom_fragments[bottom_index];
        const int bottom_position = frame_position(bottom.frame);
        if (bottom_position < 0) {
            continue;
        }
        for (std::size_t top_index = 0; top_index < top_fragments.size(); ++top_index) {
            const RowRef& top = top_fragments[top_index];
            if (frame_position(top.frame) != bottom_position + 1) {
                continue;
            }
            if (frames[top.frame].bands[top.band].staff_lines >= 4) {
                continue;
            }
            ensure_gray(bottom.frame);
            ensure_gray(top.frame);
            if (plan_partial_merge(frames, images, grays, bottom.frame, bottom.band, top.frame,
                                   top.band, prior)) {
                has_complement[bottom_index] = true;
                has_complement[bottom_fragments.size() + top_index] = true;
                break;
            }
        }
    }
    covered_count = 0;
    unmerged_count = 0;
    partial_warnings.clear();
    covered_flags.assign(partial_total, false);
    unmerged_reasons.assign(partial_total, std::string{});
    coverage_ncc.assign(partial_total, -1.0);
    coverage_number.assign(partial_total, -1.0);
    coverage_barline.assign(partial_total, -1.0);
    assembly_decisions = common::Json::array();
    for (std::size_t index = 0; index < bottom_fragments.size(); ++index) {
        if (has_complement[index]) {
            continue; // 结构互补优先：这是被切半的真实行，不判覆盖
        }
        const RowRef& partial = bottom_fragments[index];
        const SystemBand& partial_band = frames[partial.frame].bands[partial.band];
        for (const RowCandidate& complete : authoritative_complete) {
            if (complete.frame == partial.frame) {
                continue;
            }
            const SystemBand& complete_band = frames[complete.frame].bands[complete.band];
            if (complete_band.staff_lines != partial_band.staff_lines) {
                continue;
            }
            const GrayImage& partial_sample = frames[partial.frame].samples[partial.band];
            const GrayImage& complete_sample = frames[complete.frame].samples[complete.band];
            const double ncc = line_block_ncc(partial_sample, partial_band, complete_sample,
                                              complete_band, prior.staff_spacing);
            if (ncc < 0.90) {
                continue;
            }
            const double number = row_number_ncc(
                partial_sample, partial_band,
                number_row_not_clipped(partial_band, prior.staff_spacing), complete_sample,
                complete_band, number_row_not_clipped(complete_band, prior.staff_spacing));
            const bool number_ok =
                number < 0.0 ? ncc >= kRowDupClippedContentNcc : number >= kRowDupNumberNcc;
            if (!number_ok) {
                continue;
            }
            const auto complete_it =
                complete_by_ref.find(std::make_pair(complete.frame, complete.band));
            if (complete_it == complete_by_ref.end()) {
                continue;
            }
            const FragmentInfo& complete_info = *complete_it->second;
            const double barline_score =
                barline_x_match_score(bottom_infos[index].barline_xs, complete_info.barline_xs);
            const bool barline_usable =
                bottom_infos[index].barline_xs.size() >= 2 && complete_info.barline_xs.size() >= 2;
            if (barline_usable && barline_score < 0.60) {
                continue;
            }
            coverage_ncc[index] = ncc;
            coverage_number[index] = number;
            coverage_barline[index] = barline_score;
            record_covered(index, partial, RowRef{complete.frame, complete.band});
            break;
        }
    }
    for (std::size_t index = 0; index < top_fragments.size(); ++index) {
        const std::size_t partial_index = bottom_fragments.size() + index;
        if (has_complement[partial_index]) {
            continue;
        }
        const RowRef& partial = top_fragments[index];
        const SystemBand& partial_band = frames[partial.frame].bands[partial.band];
        for (const RowCandidate& complete : authoritative_complete) {
            if (complete.frame == partial.frame) {
                continue;
            }
            const SystemBand& complete_band = frames[complete.frame].bands[complete.band];
            const double ncc =
                line_block_ncc(frames[partial.frame].samples[partial.band], partial_band,
                               frames[complete.frame].samples[complete.band], complete_band,
                               prior.staff_spacing, true);
            if (ncc < 0.90) {
                continue;
            }
            const auto complete_it =
                complete_by_ref.find(std::make_pair(complete.frame, complete.band));
            if (complete_it == complete_by_ref.end()) {
                continue;
            }
            const FragmentInfo& complete_info = *complete_it->second;
            const double barline_score =
                barline_x_match_score(top_infos[index].barline_xs, complete_info.barline_xs);
            const bool barline_usable =
                top_infos[index].barline_xs.size() >= 2 && complete_info.barline_xs.size() >= 2;
            if (barline_usable && barline_score < 0.60) {
                continue;
            }
            coverage_ncc[partial_index] = ncc;
            coverage_barline[partial_index] = barline_score;
            record_covered(partial_index, partial, RowRef{complete.frame, complete.band});
            break;
        }
    }

    // ---- Phase 4：只对 residual partial 生成候选（帧序/邻域剪枝，禁止全帧 n²）----
}

void RowAssembler::record_covered(std::size_t partial_index, const RowRef& partial,
                                  const RowRef& complete) {
    covered_flags[partial_index] = true;
    ++covered_count;
    assembly_decisions.push_back(
        {{"decision", "covered"},
         {"fragment",
          {{"frame", static_cast<int>(partial.frame)},
           {"band", static_cast<int>(partial.band)},
           {"observation_id", observation_id_of(partial.frame, partial.band)}}},
         {"partner",
          {{"frame", static_cast<int>(complete.frame)},
           {"band", static_cast<int>(complete.band)},
           {"observation_id", observation_id_of(complete.frame, complete.band)}}},
         {"evidence",
          {{"line_block_ncc", coverage_ncc[partial_index]},
           {"number_ncc", coverage_number[partial_index]},
           {"barline_x_match", coverage_barline[partial_index]},
           {"structural_complement_requires_merge", 1}}}});
    PurifyWarning warning;
    warning.code = "row_partial_covered";
    warning.message = "row mode: partial row frame " + std::to_string(partial.frame) + " band " +
                      std::to_string(partial.band) + " covered by complete row frame " +
                      std::to_string(complete.frame) + " band " + std::to_string(complete.band);
    warning.where = std::nullopt;
    partial_warnings.push_back(std::move(warning));
}

int RowAssembler::frame_position(std::size_t frame) {
    for (std::size_t index = 0; index < frame_order.size(); ++index) {
        if (frame_order[index] == static_cast<int>(frame)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

FragmentInfo RowAssembler::find_complete_info(const RowRef& complete) {
    for (const FragmentInfo& info : complete_fragments) {
        if (info.frame == complete.frame && info.band == complete.band) {
            return info;
        }
    }
    return FragmentInfo{};
}
} // namespace aiaomr::purify::detail
