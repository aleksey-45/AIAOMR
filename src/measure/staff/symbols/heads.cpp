#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "../staff_common.hpp"
#include "../staff_symbols_extra.hpp"

// staff 符头后处理：模板扫描的原始候选 → 线/间网格吸附 → 形状门/去重/排序 → 精修收紧
// → 裁片顶缘梁残片过滤。被拒候选与救援分数只进 result.evidence（不猜音符）。

namespace aiaomr::measure::detail::staff {
namespace {

struct GridHit {
    int index{-1};
    double distance{1e9};
};

GridHit nearest_grid(float y, const std::vector<float>& positions,
                     const std::vector<int>& indices) {
    GridHit hit;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const double distance = std::abs(static_cast<double>(y) - positions[i]);
        if (distance < hit.distance) {
            hit.distance = distance;
            hit.index = indices[i];
        }
    }
    return hit;
}

void dedup_noteheads(std::vector<NoteHead>& heads, double median_width, double tol_deg) {
    std::vector<NoteHead> kept;
    for (const NoteHead& head : heads) {
        bool duplicate = false;
        for (NoteHead& existing : kept) {
            const double dx = std::abs(existing.cx - head.cx);
            const double dy = std::abs(existing.cy - head.cy);
            if (dx <= median_width * tol_deg && dy <= median_width * tol_deg) {
                if (head.confidence > existing.confidence) {
                    existing = head;
                }
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            kept.push_back(head);
        }
    }
    heads = std::move(kept);
}

// 精修后再做一次“裁片顶缘梁残片”几何过滤（用最终 box，不用候选预估值）：
// 谱表上方 + 贴裁片顶部 + 高<0.80deg + 宽高比>1.30 → 梁/连音线残片。
void filter_top_edge_fragments(const skeleton::MeasureCrop& crop, double deg,
                               StaffSymbols& result) {
    std::vector<NoteHead> filtered;
    filtered.reserve(result.noteheads.size());
    for (NoteHead& note_head : result.noteheads) {
        const double height_deg = static_cast<double>(note_head.box.height) / deg;
        const double width_deg = static_cast<double>(note_head.box.width) / deg;
        const double aspect =
            std::max(height_deg, width_deg) / std::max(1e-6, std::min(height_deg, width_deg));
        const double cy = static_cast<double>(note_head.box.y) + note_head.box.height / 2.0;
        const bool above_staff = cy < static_cast<double>(crop.staff_lines.front()) - 0.25 * deg;
        if (above_staff && note_head.box.y < 0.20 * crop.image.height && height_deg < 0.80 &&
            aspect > 1.30) {
            result.evidence.push_back({"notehead_top_edge_fragment", note_head.box, 0.0,
                                       "beam/slur fragment at crop top edge"});
            continue;
        }
        filtered.push_back(note_head);
    }
    result.noteheads = std::move(filtered);
}

} // namespace

std::vector<NoteHead> refine_noteheads(const skeleton::MeasureCrop& crop, double deg,
                                       const cv::Mat& ink_full,
                                       const std::vector<headscan::RawNoteHead>& raw,
                                       const NoteGrid& grid, const StaffSymbolOptions& options,
                                       StaffSymbols& result) {
    const std::vector<float>& grid_y = grid.y;
    const std::vector<int>& grid_steps = grid.steps;

    std::vector<NoteHead> heads;
    for (const headscan::RawNoteHead& candidate : raw) {
        const GridHit hit = nearest_grid(candidate.cy, grid_y, grid_steps);
        const bool on_line = (hit.index % 2) == 0;
        double tolerance =
            on_line ? options.noteheads.line_tol_deg : options.noteheads.space_tol_deg;
        // 合法谱线外符头（上方/下方延伸音）：网格外推位附近、且 WZNCC 证据够强时用更松容差
        // （加线上/下延伸音）；离谱外线超过 max_gap 的不放宽。
        const int grid_step = hit.index >= 0 && hit.index < static_cast<int>(grid_steps.size())
                                  ? grid_steps[static_cast<std::size_t>(hit.index)]
                                  : 0;
        if (grid_step < -1 || grid_step > 9) {
            const double gap_deg =
                grid_step < 0 ? (static_cast<double>(crop.staff_lines.front()) - candidate.cy) / deg
                              : (candidate.cy - static_cast<double>(crop.staff_lines.back())) / deg;
            if (candidate.weighted_ncc >= options.noteheads.off_staff_min_evidence &&
                gap_deg <= options.noteheads.off_staff_max_gap_deg) {
                tolerance = std::max(tolerance, options.noteheads.off_staff_tol_deg);
            }
        }
        if (hit.distance / deg > tolerance) {
            result.evidence.push_back(
                {"notehead_off_staff", candidate.box, 0.0, "notehead_off_staff"});
            continue;
        }
        NoteHeadPosition position =
            on_line ? NoteHeadPosition::kOnLine : NoteHeadPosition::kInSpace;
        const int line_index = on_line ? 2 + hit.index / 2 : -1;
        const int space_index = on_line ? -1 : 2 + (hit.index - 1) / 2;
        // M-78：贴裁片顶部、在当前谱表上方且宽扁的候选（高<0.80deg、宽高比>1.30）是
        // 裁片顶缘带入的梁/连音线残片；真实谱线外头（yuai/stay ≥0.786deg）不满足该组合。
        const double head_aspect =
            std::max(candidate.width_deg, candidate.height_deg) /
            std::max(1e-6, std::min(candidate.width_deg, candidate.height_deg));
        const bool above_staff =
            candidate.cy < static_cast<double>(crop.staff_lines.front()) - 0.25 * deg;
        if (above_staff && candidate.box.y < 0.20 * crop.image.height &&
            candidate.height_deg < 0.80 && head_aspect > 1.30) {
            continue;
        }
        NoteHead head;
        head.box = candidate.box;
        head.cx = candidate.cx;
        head.cy = candidate.cy;
        head.line_index = line_index;
        head.space_index = space_index;
        head.position = position;
        head.fill = candidate.fill_kind;
        head.width_deg = static_cast<float>(candidate.width_deg);
        head.height_deg = static_cast<float>(candidate.height_deg);
        head.angle_deg = static_cast<float>(candidate.angle_deg);
        head.ellipse_width_deg = static_cast<float>(candidate.template_width_deg);
        head.ellipse_height_deg = static_cast<float>(candidate.template_height_deg);
        head.ellipse_angle_deg = static_cast<float>(candidate.angle_deg);
        head.aspect = static_cast<float>(candidate.aspect);
        head.confidence =
            static_cast<float>(std::clamp(0.5 + 0.5 * candidate.circularity, 0.0, 1.0));
        if (candidate.rescued) {
            // 救援符头的 WZNCC/raw 分数进 evidence，便于复核相对门是否合理（M4 诊断）。
            char label[96];
            std::snprintf(label, sizeof(label), "raw=%.3f wz=%.3f", candidate.raw_ncc,
                          candidate.weighted_ncc);
            result.evidence.push_back(
                {"notehead_score", candidate.box, candidate.weighted_ncc, label});
        }
        heads.push_back(head);
    }

    if (!heads.empty()) {
        std::vector<double> widths;
        widths.reserve(heads.size());
        for (const NoteHead& head : heads) {
            widths.push_back(head.width_deg);
        }
        dedup_noteheads(heads, median(widths), options.noteheads.dedup_dist_ratio);
    }

    std::sort(heads.begin(), heads.end(), [](const NoteHead& left, const NoteHead& right) {
        if (left.cx != right.cx) {
            return left.cx < right.cx;
        }
        return left.cy < right.cy;
    });
    std::vector<NoteHead> shaped;
    shaped.reserve(heads.size());
    for (NoteHead head : heads) {
        if (!refine_head(ink_full, crop.staff_lines, deg, head)) {
            result.evidence.push_back(
                {"notehead_flat_shape", head.box, 0.0, "notehead_flat_shape"});
            continue;
        }
        shaped.push_back(head);
    }
    result.noteheads = std::move(shaped);
    filter_top_edge_fragments(crop, deg, result);
    return std::move(result.noteheads);
}

} // namespace aiaomr::measure::detail::staff
