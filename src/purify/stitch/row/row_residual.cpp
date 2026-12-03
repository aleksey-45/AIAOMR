#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "row_assembler.hpp"
#include "row_model.hpp"

namespace aiaomr::purify::detail {
namespace {

// 最大权二分匹配（Hungarian，O(n³)）；返回每行匹配到的列（-1=未匹配）。
// 左侧 staff partial、右侧 tab partial；权重 <=0 的边视为不可配，允许 unmatched。
std::vector<int> hungarian_max_assignment(const std::vector<std::vector<double>>& weight) {
    std::vector<int> assignment;
    const int rows = static_cast<int>(weight.size());
    assignment.assign(static_cast<std::size_t>(std::max(0, rows)), -1);
    if (rows == 0) {
        return assignment;
    }
    const int cols = static_cast<int>(weight.front().size());
    if (cols == 0) {
        return assignment;
    }
    const int size = std::max(rows, cols);
    std::vector<std::vector<double>> cost(static_cast<std::size_t>(size),
                                          std::vector<double>(static_cast<std::size_t>(size), 0.0));
    for (int i = 0; i < size; ++i) {
        for (int j = 0; j < size; ++j) {
            const double benefit = (i < rows && j < cols) ? std::max(0.0, weight[i][j]) : 0.0;
            cost[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = -benefit;
        }
    }
    // Hungarian 最小代价（1-indexed；内部用 cost 的负收益，等价最大权）。
    const double inf = 1e18;
    std::vector<double> u(static_cast<std::size_t>(size) + 1, 0.0);
    std::vector<double> v(static_cast<std::size_t>(size) + 1, 0.0);
    std::vector<int> p(static_cast<std::size_t>(size) + 1, 0);
    std::vector<int> way(static_cast<std::size_t>(size) + 1, 0);
    for (int i = 1; i <= size; ++i) {
        p[0] = i;
        int j0 = 0;
        std::vector<double> minv(static_cast<std::size_t>(size) + 1, inf);
        std::vector<char> used(static_cast<std::size_t>(size) + 1, 0);
        do {
            used[static_cast<std::size_t>(j0)] = 1;
            const int i0 = p[static_cast<std::size_t>(j0)];
            double delta = inf;
            int j1 = 0;
            for (int j = 1; j <= size; ++j) {
                if (used[static_cast<std::size_t>(j)]) {
                    continue;
                }
                const double cur =
                    cost[static_cast<std::size_t>(i0 - 1)][static_cast<std::size_t>(j - 1)] -
                    u[static_cast<std::size_t>(i0)] - v[static_cast<std::size_t>(j)];
                if (cur < minv[static_cast<std::size_t>(j)]) {
                    minv[static_cast<std::size_t>(j)] = cur;
                    way[static_cast<std::size_t>(j)] = j0;
                }
                if (minv[static_cast<std::size_t>(j)] < delta) {
                    delta = minv[static_cast<std::size_t>(j)];
                    j1 = j;
                }
            }
            for (int j = 0; j <= size; ++j) {
                if (used[static_cast<std::size_t>(j)]) {
                    u[static_cast<std::size_t>(p[static_cast<std::size_t>(j)])] += delta;
                    v[static_cast<std::size_t>(j)] -= delta;
                } else {
                    minv[static_cast<std::size_t>(j)] -= delta;
                }
            }
            j0 = j1;
        } while (p[static_cast<std::size_t>(j0)] != 0);
        do {
            const int j1 = way[static_cast<std::size_t>(j0)];
            p[static_cast<std::size_t>(j0)] = p[static_cast<std::size_t>(j1)];
            j0 = j1;
        } while (j0 != 0);
    }
    for (int j = 1; j <= size; ++j) {
        const int i = p[static_cast<std::size_t>(j)];
        if (i >= 1 && i <= rows && j <= cols &&
            weight[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(j - 1)] > 0.0) {
            assignment[static_cast<std::size_t>(i - 1)] = j - 1;
        }
    }
    return assignment;
}

// 合成行是否与某条权威完整行重复（同内容多帧）：结构一致 + 内容/号行 NCC。
bool synthetic_duplicates_complete(const RowCandidate& merged,
                                   const std::vector<RowCandidate>& authoritative,
                                   const std::vector<FrameBands>& frames) {
    for (const RowCandidate& complete : authoritative) {
        if (complete.frame == merged.frame || complete.frame == merged.lower_frame) {
            continue;
        }
        const SystemBand& other_band = frames[complete.frame].bands[complete.band];
        if (!row_structure_compatible(merged.meta, other_band)) {
            continue;
        }
        const GrayImage& other_sample = frames[complete.frame].samples[complete.band];
        const double content =
            row_content_ncc(merged.sample, merged.meta, other_sample, other_band);
        const double number = row_number_ncc(merged.sample, merged.meta, true, other_sample,
                                             other_band, other_band.y0 > row_top_glue_px(other_band.y1 - other_band.y0));
        if (number < 0.0 ? content >= kRowDupClippedContentNcc
                         : (content >= kRowDupContentNcc && number >= kRowDupNumberNcc)) {
            return true;
        }
    }
    return false;
}
} // namespace

void RowAssembler::record_unmerged(std::size_t partial_index, const RowRef& partial,
                                   const std::string& reason) {
    if (unmerged_reasons[partial_index].empty()) {
        ++unmerged_count;
    }
    unmerged_reasons[partial_index] = reason;
    assembly_decisions.push_back(
        {{"decision", "unmerged"},
         {"fragment",
          {{"frame", static_cast<int>(partial.frame)},
           {"band", static_cast<int>(partial.band)},
           {"observation_id", observation_id_of(partial.frame, partial.band)}}},
         {"reason", reason}});
    const SystemBand& band = frames[partial.frame].bands[partial.band];
    std::string missing_block;
    if (band.staff_lines >= 4) {
        missing_block = "staff half present (number row + 5 staff lines), missing TAB half";
    } else if (band.tab_lines >= 1) {
        missing_block = "TAB half present, missing staff half + printed number row";
    } else {
        missing_block = "no staff/TAB block complete enough to rebuild the row";
    }
    PurifyWarning warning;
    warning.code = "row_partial_unmerged";
    warning.message =
        "row mode: unmerged partial row frame " + std::to_string(partial.frame) + " band " +
        std::to_string(partial.band) + " (y=[" + std::to_string(band.y0) + "," +
        std::to_string(band.y1) + ") staff=" + std::to_string(band.staff_lines) +
        " tab=" + std::to_string(band.tab_lines) + "): " + missing_block + "; " + reason;
    warning.where = std::nullopt;
    partial_warnings.push_back(std::move(warning));
}

void RowAssembler::generate_residual_candidates() {
    residual_bottoms.clear();
    residual_tops.clear();
    for (std::size_t index = 0; index < bottom_fragments.size(); ++index) {
        if (!covered_flags[index]) {
            residual_bottoms.push_back(index);
        }
    }
    for (std::size_t index = 0; index < top_fragments.size(); ++index) {
        if (!covered_flags[bottom_fragments.size() + index]) {
            residual_tops.push_back(index);
        }
    }
    const auto order_position = [&](std::size_t frame) {
        for (std::size_t index = 0; index < frame_order.size(); ++index) {
            if (frame_order[index] == static_cast<int>(frame)) {
                return static_cast<int>(index);
            }
        }
        return -1;
    };
    pair_candidates.clear();
    candidate_edges = 0;
    constexpr int kMaxGraphDistance = 2; // overlap graph 路径长度（结构距离，非帧号差）
    constexpr double kMinCandidateScore = 0.32;
    for (std::size_t bottom_slot = 0; bottom_slot < residual_bottoms.size(); ++bottom_slot) {
        const std::size_t bottom_index = residual_bottoms[bottom_slot];
        const RowRef& bottom = bottom_fragments[bottom_index];
        const SystemBand& bottom_band = frames[bottom.frame].bands[bottom.band];
        if (bottom_band.tab_lines >= complete_tab_lines) {
            continue;
        }
        const int bottom_position = order_position(bottom.frame);
        for (std::size_t top_slot = 0; top_slot < residual_tops.size(); ++top_slot) {
            const std::size_t top_index = residual_tops[top_slot];
            const RowRef& top = top_fragments[top_index];
            const SystemBand& top_band = frames[top.frame].bands[top.band];
            if (top.frame == bottom.frame || top_band.staff_lines >= 4) {
                continue;
            }
            // 方向 + overlap graph 路径长度约束（替代固定帧号窗口/相邻帧台阶分）。
            if (bottom_position < 0) {
                continue;
            }
            const int top_position = order_position(top.frame);
            if (top_position <= bottom_position) {
                continue;
            }
            const int graph_distance =
                (bottom.frame < graph_dist.size() && top.frame < graph_dist.size())
                    ? graph_dist[bottom.frame][top.frame]
                    : (1 << 20);
            if (graph_distance < 1 || graph_distance > kMaxGraphDistance) {
                continue;
            }
            const double frame_order_score = 1.0 / static_cast<double>(graph_distance);
            const FragmentInfo& bottom_info = bottom_infos[bottom_index];
            const FragmentInfo& top_info = top_infos[top_index];
            if (bottom_info.ui_ratio > 0.5 || top_info.ui_ratio > 0.5) {
                continue;
            }
            ensure_gray(bottom.frame);
            ensure_gray(top.frame);
            std::optional<RowCandidate> merged = plan_partial_merge(
                frames, images, grays, bottom.frame, bottom.band, top.frame, top.band, prior);
            if (!merged) {
                continue;
            }
            ++candidate_edges;
            PairCandidate candidate;
            candidate.bottom_index = bottom_index;
            candidate.top_index = top_index;
            candidate.barline_score = merged->confidence;
            candidate.layout_score = 1.0; // plan_partial_merge 已校验线数/弦距/行高
            candidate.frame_order_score = frame_order_score;
            candidate.quality_score = std::min(bottom_info.quality, top_info.quality);
            candidate.ui_penalty = 0.5 * (bottom_info.ui_ratio + top_info.ui_ratio);
            const double number_evidence =
                std::min(1.0, static_cast<double>(bottom_info.number_ink) / 200.0);
            const double barline_score =
                barline_x_match_score(bottom_info.barline_xs, top_info.barline_xs);
            candidate.barline_score =
                std::clamp(0.5 * merged->confidence + 0.5 * barline_score, 0.0, 1.0);
            candidate.score = 0.35 * candidate.barline_score + 0.20 * candidate.frame_order_score +
                              0.20 * candidate.quality_score + 0.15 * candidate.layout_score +
                              0.10 * number_evidence - 0.20 * candidate.ui_penalty;
            candidate.row = std::move(*merged);
            if (candidate.score >= kMinCandidateScore) {
                pair_candidates.push_back(std::move(candidate));
            }
        }
    }
}

std::optional<StitchOutput> RowAssembler::merge_residual_candidates() {
    // ---- Phase 5/6：结构打分 + Hungarian 最大权分配（不贪心，允许 unmatched）----
    std::vector<int> residual_bottom_slot(bottom_fragments.size(), -1);
    std::vector<int> residual_top_slot(top_fragments.size(), -1);
    for (std::size_t slot = 0; slot < residual_bottoms.size(); ++slot) {
        residual_bottom_slot[residual_bottoms[slot]] = static_cast<int>(slot);
    }
    for (std::size_t slot = 0; slot < residual_tops.size(); ++slot) {
        residual_top_slot[residual_tops[slot]] = static_cast<int>(slot);
    }
    std::vector<std::vector<double>> weight(residual_bottoms.size(),
                                            std::vector<double>(residual_tops.size(), 0.0));
    std::vector<std::vector<int>> candidate_at(residual_bottoms.size(),
                                               std::vector<int>(residual_tops.size(), -1));
    for (std::size_t index = 0; index < pair_candidates.size(); ++index) {
        const int bottom_slot = residual_bottom_slot[pair_candidates[index].bottom_index];
        const int top_slot = residual_top_slot[pair_candidates[index].top_index];
        if (bottom_slot < 0 || top_slot < 0) {
            continue;
        }
        if (pair_candidates[index].score >
            weight[static_cast<std::size_t>(bottom_slot)][static_cast<std::size_t>(top_slot)]) {
            weight[static_cast<std::size_t>(bottom_slot)][static_cast<std::size_t>(top_slot)] =
                pair_candidates[index].score;
            candidate_at[static_cast<std::size_t>(bottom_slot)]
                        [static_cast<std::size_t>(top_slot)] = static_cast<int>(index);
        }
    }
    const std::vector<int> assignment = hungarian_max_assignment(weight);
    std::vector<uint8_t> used(bottom_fragments.size() + top_fragments.size(), false);
    merged_rows.clear();
    std::vector<std::string> merged_warnings;
    int matched_pairs = 0;
    int synthesis_duplicates = 0;
    for (std::size_t bottom_slot = 0; bottom_slot < assignment.size(); ++bottom_slot) {
        const int top_slot = assignment[bottom_slot];
        if (top_slot < 0) {
            continue;
        }
        const int candidate_index = candidate_at[bottom_slot][static_cast<std::size_t>(top_slot)];
        if (candidate_index < 0) {
            continue;
        }
        const PairCandidate& candidate = pair_candidates[static_cast<std::size_t>(candidate_index)];
        RowCandidate& merged = pair_candidates[static_cast<std::size_t>(candidate_index)].row;
        // ---- Phase 7：合成验证（线数/号行已由 plan 校验；再与权威完整行去重）----
        if (synthetic_duplicates_complete(merged, authoritative_complete, frames)) {
            ++synthesis_duplicates;
            assembly_decisions.push_back(
                {{"decision", "duplicate"},
                 {"fragment",
                  {{"frame", static_cast<int>(merged.frame)},
                   {"band", static_cast<int>(merged.band)},
                   {"observation_id", observation_id_of(merged.frame, merged.band)}}},
                 {"partner",
                  {{"frame", static_cast<int>(merged.lower_frame)},
                   {"band", static_cast<int>(merged.lower_band)},
                   {"observation_id", observation_id_of(merged.lower_frame, merged.lower_band)}}},
                 {"evidence", {{"reason", "synthetic row duplicates authoritative complete"}}}});
            record_covered(residual_bottoms[bottom_slot],
                           bottom_fragments[residual_bottoms[bottom_slot]],
                           RowRef{merged.lower_frame, merged.lower_band});
            record_covered_top(residual_tops[static_cast<std::size_t>(top_slot)],
                               top_fragments[residual_tops[static_cast<std::size_t>(top_slot)]],
                               RowRef{merged.frame, merged.band});
            used[residual_bottoms[bottom_slot]] = true;
            used[bottom_fragments.size() + residual_tops[static_cast<std::size_t>(top_slot)]] =
                true;
            continue;
        }
        ++matched_pairs;
        used[residual_bottoms[bottom_slot]] = true;
        used[bottom_fragments.size() + residual_tops[static_cast<std::size_t>(top_slot)]] = true;
        assembly_decisions.push_back(
            {{"decision", "merged"},
             {"fragment_a",
              {{"frame", static_cast<int>(merged.frame)},
               {"band", static_cast<int>(merged.band)},
               {"observation_id", observation_id_of(merged.frame, merged.band)}}},
             {"fragment_b",
              {{"frame", static_cast<int>(merged.lower_frame)},
               {"band", static_cast<int>(merged.lower_band)},
               {"observation_id", observation_id_of(merged.lower_frame, merged.lower_band)}}},
             {"seam",
              {{"kind", "upper_frame_bottom"},
               {"upper_row0", merged.upper_y0},
               {"lower_end", merged.lower_end},
               {"shift", merged.lower_shift}}},
             {"score",
              {{"total", candidate.score},
               {"barline", candidate.barline_score},
               {"frame_order", candidate.frame_order_score},
               {"quality", candidate.quality_score},
               {"layout", candidate.layout_score},
               {"ui_penalty", candidate.ui_penalty}}},
             {"confidence", merged.confidence}});
        merged_warnings.push_back(
            "row mode: merged partial row frame " + std::to_string(merged.frame) + " band " +
            std::to_string(merged.band) + " [row " + std::to_string(merged.upper_y0) + "," +
            std::to_string(images[merged.frame].height) + ") + frame " +
            std::to_string(merged.lower_frame) + " band " + std::to_string(merged.lower_band) +
            " [1," + std::to_string(merged.lower_end) + "); staff lines 1-5, TAB strings 1-" +
            std::to_string(prior.tab_lines) +
            ", seam at upper frame bottom, shift=" + std::to_string(merged.lower_shift) +
            ", confidence=" + std::to_string(merged.confidence) +
            ", score=" + std::to_string(candidate.score) +
            " (barline=" + std::to_string(candidate.barline_score) +
            ", frame_order=" + std::to_string(candidate.frame_order_score) +
            ", quality=" + std::to_string(candidate.quality_score) + ")");
        merged_rows.push_back(std::move(merged));
    }
    // 未被分配/未参与的 residual partial：保持 unmerged（不硬拼）。
    for (const std::size_t bottom_index : residual_bottoms) {
        if (used[bottom_index]) {
            continue;
        }
        record_unmerged(bottom_index, bottom_fragments[bottom_index],
                        "no complete row with matching content; and no complementary TAB half "
                        "passed structural thresholds (frame-order/local window/barline/layout/"
                        "quality)");
    }
    for (const std::size_t top_index : residual_tops) {
        const std::size_t partial_index = bottom_fragments.size() + top_index;
        if (used[partial_index]) {
            continue;
        }
        record_unmerged(partial_index, top_fragments[top_index],
                        "no complete row with matching content; and no complementary staff half "
                        "passed structural thresholds (frame-order/local window/barline/layout/"
                        "quality)");
    }
    for (const std::string& message : merged_warnings) {
        PurifyWarning warning;
        warning.code = "row_partial_merged";
        warning.message = message;
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
    }
    for (PurifyWarning& warning : partial_warnings) {
        out.warnings.push_back(std::move(warning));
    }
    // 汇总给 assembly report 用。
    residual_total = static_cast<int>(residual_bottoms.size() + residual_tops.size());
    assembly_candidate_edges = candidate_edges;
    assembly_matched = matched_pairs;
    assembly_duplicates = synthesis_duplicates;
    if (complete_rows.empty() && merged_rows.empty()) {
        PurifyWarning warning;
        warning.code = "row_mode_fallback";
        warning.message =
            "row mode: no complete rows detected; falling back to ordered system stitching";
        warning.where = std::nullopt;
        out.warnings.push_back(std::move(warning));
        return stitch_systems_ordered(images, masks, options);
    }

    // 3) 完整行 + 合并行一起做内容去重。
    return std::nullopt;
}
} // namespace aiaomr::purify::detail
