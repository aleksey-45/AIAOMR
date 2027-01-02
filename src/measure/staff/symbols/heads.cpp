#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../../internal/evidence_semantics.hpp"
#include "../head/internal.hpp"
#include "../staff_common.hpp"

// staff 符头后处理：模板扫描的原始候选 → 线/间网格吸附 → 形状门/去重/排序 → 精修收紧
// → 裁片顶缘梁残片过滤。被拒候选与扩展判定分数只进 result.evidence（不猜音符）。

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

constexpr std::size_t kNoEvidence = static_cast<std::size_t>(-1);

// 顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过
// kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。旧实现用 0.20*image.height
// 近似“贴顶”，会随裁片高度（是否含 TAB 行/页边距）漂移；改为与裁片高度无关的 deg 距离。
constexpr double kTopEdgeBandDeg = 3.3;
constexpr double kTopEdgeAboveStaffMarginDeg = 0.25;
constexpr double kTopEdgeMaxHeightDeg = 0.80;
constexpr double kTopEdgeMinAspect = 1.30;

bool top_edge_fragment(const common::Rect& box, double deg, double staff_top) {
    if (!(deg > 0.0)) {
        return false;
    }
    const double height_deg = static_cast<double>(box.height) / deg;
    const double width_deg = static_cast<double>(box.width) / deg;
    const double aspect =
        std::max(height_deg, width_deg) / std::max(1e-6, std::min(height_deg, width_deg));
    const double cy = static_cast<double>(box.y) + box.height / 2.0;
    const bool above_staff = cy < staff_top - kTopEdgeAboveStaffMarginDeg * deg;
    const bool in_top_boundary_band = static_cast<double>(box.y) < kTopEdgeBandDeg * deg;
    return above_staff && in_top_boundary_band && height_deg < kTopEdgeMaxHeightDeg &&
           aspect > kTopEdgeMinAspect;
}

// 候选符头 + 它对应的 notehead_score 证据下标（非扩展判定为 kNoEvidence）。后续去重/精修/
// 顶缘过滤会淘汰候选，同步收集被淘汰候选的 score 证据下标，最终删掉孤儿 accepted 证据，
// 避免被拒候选的 notehead_score 仍被 audit 当已解释墨迹。
struct CandidateHead {
    NoteHead head;
    std::size_t score_evidence{kNoEvidence};
    int raw_index{-1}; // B6：对应 raw 候选下标，用于回填 trace.accepted
};

void dedup_noteheads(std::vector<CandidateHead>& heads, double median_width, double tol_deg,
                     std::vector<std::size_t>& orphan_evidence) {
    std::vector<CandidateHead> kept;
    for (const CandidateHead& candidate : heads) {
        const NoteHead& head = candidate.head;
        bool duplicate = false;
        for (CandidateHead& existing : kept) {
            const double dx = std::abs(existing.head.cx - head.cx);
            const double dy = std::abs(existing.head.cy - head.cy);
            if (dx <= median_width * tol_deg && dy <= median_width * tol_deg) {
                if (head.confidence > existing.head.confidence) {
                    if (existing.score_evidence != kNoEvidence) {
                        orphan_evidence.push_back(existing.score_evidence);
                    }
                    existing = candidate;
                } else if (candidate.score_evidence != kNoEvidence) {
                    orphan_evidence.push_back(candidate.score_evidence);
                }
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            kept.push_back(candidate);
        }
    }
    heads = std::move(kept);
}

// 精修后再做一次“裁片顶缘梁残片”几何过滤（用最终 box，不用候选预估值）。
void filter_top_edge_fragments(const skeleton::MeasureInput& crop, double deg,
                               std::vector<CandidateHead>& heads, StaffSymbols& result,
                               std::vector<std::size_t>& orphan_evidence) {
    std::vector<CandidateHead> filtered;
    filtered.reserve(heads.size());
    for (const CandidateHead& candidate : heads) {
        const NoteHead& note_head = candidate.head;
        if (top_edge_fragment(note_head.box, deg, crop.staff_lines.front())) {
            result.evidence.push_back({detail::kEvidenceNoteheadTopEdge, note_head.box, 0.0,
                                       "beam/slur fragment at crop top edge"});
            if (candidate.score_evidence != kNoEvidence) {
                orphan_evidence.push_back(candidate.score_evidence);
            }
            continue;
        }
        filtered.push_back(candidate);
    }
    heads = std::move(filtered);
}

// 空心符头实测墨环宽度区间（deg）：现有 P/V 真实二分/全音符最小 1.12、最大 2.05；
// 高音八分音符的符尾湾（符干+符尾围出的竖长白隙）虽能过空心模板与洞闸，但剥掉谱线后
// 墨环宽只有 0.92–0.95（宽/高 0.76–0.83），不是符头。旧下限 0.85 会把这种符尾湾
// 收成二分音符（A1 detect staff_gallery bar 6/9 各多 2 个 hollow 假符头）。
constexpr double kHollowMinWidthDeg = 1.05;
constexpr double kHollowMaxWidthDeg = 2.05;

bool refine_head(const cv::Mat& ink_full, const std::vector<float>& staff_lines, double deg,
                 NoteHead& head) {
    const cv::Rect box(head.box.x, head.box.y, head.box.width, head.box.height);
    const cv::Rect clipped = box & cv::Rect(0, 0, ink_full.cols, ink_full.rows);
    if (clipped.empty()) {
        return true;
    }
    cv::Mat patch;
    cv::threshold(ink_full(clipped), patch, 0.5, 255, cv::THRESH_BINARY);
    patch.convertTo(patch, CV_8U);
    // 去掉穿过候选框的谱线，剩余墨迹才是符头本体。
    for (float line : staff_lines) {
        const int ly = static_cast<int>(std::lround(line));
        for (int dy = -1; dy <= 1; ++dy) {
            const int global_y = ly + dy;
            if (global_y >= clipped.y && global_y < clipped.br().y) {
                patch.row(global_y - clipped.y).setTo(0);
            }
        }
    }
    cv::Rect ink_box;
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(patch, labels, stats, centroids, 8, CV_32S);
    int largest = -1;
    int largest_area = 0;
    for (int index = 1; index < count; ++index) {
        const int area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (area > largest_area) {
            largest_area = area;
            largest = index;
        }
    }
    // 面积阈值按 deg^2 归一（M-74：原固定 8px^2；0.028deg^2 在 deg≈17 时≈8px^2）。
    constexpr double kRefineMinAreaDeg2 = 0.028;
    const int refine_min_area =
        std::max(1, static_cast<int>(std::lround(kRefineMinAreaDeg2 * deg * deg)));
    if (largest > 0 && largest_area >= refine_min_area) {
        ink_box = cv::Rect{
            stats.at<int>(largest, cv::CC_STAT_LEFT), stats.at<int>(largest, cv::CC_STAT_TOP),
            stats.at<int>(largest, cv::CC_STAT_WIDTH), stats.at<int>(largest, cv::CC_STAT_HEIGHT)};
        // 谱线行被擦后，符头可能上下分成两块；并把“与主体同 x 区间”的碎块并回，
        // 但不并左侧的 ♭/符干（x 区间不重叠）。
        for (int index = 1; index < count; ++index) {
            if (index == largest || stats.at<int>(index, cv::CC_STAT_AREA) < refine_min_area) {
                continue;
            }
            const cv::Rect other{
                stats.at<int>(index, cv::CC_STAT_LEFT), stats.at<int>(index, cv::CC_STAT_TOP),
                stats.at<int>(index, cv::CC_STAT_WIDTH), stats.at<int>(index, cv::CC_STAT_HEIGHT)};
            const int overlap = std::min(ink_box.x + ink_box.width, other.x + other.width) -
                                std::max(ink_box.x, other.x);
            if (overlap < std::min(ink_box.width, other.width) / 2) {
                continue;
            }
            ink_box |= other;
        }
    } else {
        // 视频/模糊帧里符头可能被谱线切成细碎块：按行/列投影找“符头主体条带”，
        // 避免把上方/下方符干一起算进 bbox。
        std::vector<int> row_counts(patch.rows, 0);
        int max_row = 0;
        for (int row = 0; row < patch.rows; ++row) {
            row_counts[row] = cv::countNonZero(patch.row(row));
            max_row = std::max(max_row, row_counts[row]);
        }
        if (max_row < 3) {
            return true;
        }
        int top = -1;
        int bottom = -1;
        for (int row = 0; row < patch.rows; ++row) {
            if (row_counts[row] >= std::max(2, max_row / 2)) {
                if (top < 0) {
                    top = row;
                }
                bottom = row;
            }
        }
        if (top < 0) {
            return true;
        }
        int left = patch.cols;
        int right = -1;
        for (int row = top; row <= bottom; ++row) {
            for (int x = 0; x < patch.cols; ++x) {
                if (patch.at<uint8_t>(row, x) != 0) {
                    left = std::min(left, x);
                    right = std::max(right, x);
                }
            }
        }
        if (right < left) {
            return true;
        }
        ink_box = cv::Rect{left, top, right - left + 1, bottom - top + 1};
    }
    const double height_deg = ink_box.height / deg;
    const double aspect =
        ink_box.height > 0 ? static_cast<double>(ink_box.width) / ink_box.height : 0.0;
    if (height_deg < 0.55 || aspect > 2.2 || aspect < 0.60) {
        return false;
    }
    // 候选框可能带着紧贴的 ♭/符干；按收紧后的 bbox 写回符头。
    head.box =
        common::Rect{clipped.x + ink_box.x, clipped.y + ink_box.y, ink_box.width, ink_box.height};
    head.cx = static_cast<float>(head.box.x) + head.box.width / 2.0f;
    head.cy = static_cast<float>(head.box.y) + head.box.height / 2.0f;
    head.width_deg = static_cast<float>(head.box.width / deg);
    head.height_deg = static_cast<float>(head.box.height / deg);
    head.aspect = head.width_deg / std::max(1.0f, head.height_deg);
    // 收紧后重判实心/空心：连 ♭/符干 会制造假白洞；用洞面积 + 去谱线行墨迹填充率修正。
    const cv::Rect tight_rect(head.box.x, head.box.y, head.box.width, head.box.height);
    cv::Mat tight;
    cv::threshold(ink_full(tight_rect), tight, 0.5, 255, cv::THRESH_BINARY);
    tight.convertTo(tight, CV_8U);
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(tight, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);
    double hole_area = 0.0;
    for (std::size_t contour_index = 0; contour_index < contours.size(); ++contour_index) {
        if (hierarchy[contour_index][3] >= 0) {
            hole_area += cv::contourArea(contours[contour_index]);
        }
    }
    cv::Mat erased_tight = tight.clone();
    int valid_rows = 0;
    for (int row = 0; row < tight.rows; ++row) {
        const int global_y = head.box.y + row;
        bool on_line = false;
        for (float line : staff_lines) {
            if (std::abs(global_y - static_cast<int>(std::lround(line))) <= 1) {
                on_line = true;
                break;
            }
        }
        if (on_line) {
            erased_tight.row(row).setTo(0);
        } else {
            ++valid_rows;
        }
    }
    const double ink_fraction =
        valid_rows > 0
            ? static_cast<double>(cv::countNonZero(erased_tight)) / (valid_rows * tight.cols)
            : 1.0;
    const double box_area = std::max(1, tight.rows * tight.cols);
    bool crosses_staff_line = false;
    for (float line : staff_lines) {
        if (line >= static_cast<float>(head.box.y) && line < static_cast<float>(head.box.y1())) {
            crosses_staff_line = true;
            break;
        }
    }
    if (head.fill == NoteHeadFill::kHollow && ink_fraction >= 0.66 &&
        (hole_area < 0.06 * box_area || (crosses_staff_line && hole_area < 0.15 * box_area))) {
        // 谱线穿过空心头时白洞会被切成两半；用填充率兜底，避免把实心符头判成空心。
        head.fill = NoteHeadFill::kFilled;
    }
    const double width_deg = static_cast<double>(ink_box.width) / deg;
    // 实心符头真实宽度 p90≈1.29deg / 空心 1.12–2.05deg；超界基本是梁/黑块被大模板罩住。
    if (head.fill == NoteHeadFill::kFilled && width_deg > 1.55) {
        return false;
    }
    if (head.fill == NoteHeadFill::kHollow &&
        (width_deg < kHollowMinWidthDeg || width_deg > kHollowMaxWidthDeg)) {
        return false;
    }
    return true;
}

} // namespace

std::vector<NoteHead> refine_noteheads(const skeleton::MeasureInput& crop, double deg,
                                       const cv::Mat& ink_full, const cv::Mat& ink_float,
                                       const cv::Mat& line_mask,
                                       const std::vector<headscan::RawNoteHead>& raw,
                                       const NoteGrid& grid, const StaffSymbolOptions& options,
                                       StaffSymbols& result) {
    const std::vector<float>& grid_y = grid.y;
    const std::vector<int>& grid_steps = grid.steps;

    std::vector<CandidateHead> heads;
    std::vector<std::size_t> orphan_evidence;
    // B6：每个 raw 候选的检查/placement trace；最终按是否存活回填 accepted 并写入 result。
    std::vector<std::vector<DecisionTrace>> raw_traces(raw.size());
    for (std::size_t raw_index = 0; raw_index < raw.size(); ++raw_index) {
        const headscan::RawNoteHead& candidate = raw[raw_index];
        raw_traces[raw_index] = candidate.traces;
        const GridHit hit = nearest_grid(candidate.cy, grid_y, grid_steps);
        const bool on_line = (hit.index % 2) == 0;
        // 合法谱线外符头（上方/下方延伸音）：网格外推位附近、且 WZNCC 证据够强时用更松容差
        // （加线上/下延伸音）；离谱外线超过 max_gap 的不放宽。nearest_grid 返回的 hit.index
        // 就是网格 step（不是数组下标）；容差/placement 走 head 决策表（evaluate_head_placement）。
        const int grid_step = hit.index;
        const bool outside_grid = grid_step < -1 || grid_step > 9;
        // 加权 ZNCC 只被 off-staff placement 与 extended evidence 消费：其余 on-grid、非
        // extended 候选在复核时不算，这里也不补算（保持原值 0）。补算用复核记下的同一
        // patch/模板/权重/线掩码，数值与复核时立即算逐位相同。
        double weighted_ncc = candidate.weighted_ncc;
        if (candidate.wz_template >= 0 && (outside_grid || candidate.extended)) {
            const std::vector<headscan::HeadTemplate>& templates = headscan::templates_for_deg(deg);
            const headscan::HeadTemplate& matched =
                templates[static_cast<std::size_t>(candidate.wz_template)];
            weighted_ncc =
                headscan::weighted_zncc_best(ink_float, matched.image, matched.weight, line_mask,
                                             candidate.wz_patch, headscan::kWzLineWeight);
        }
        const double gap_deg =
            !outside_grid   ? 0.0
            : grid_step < 0 ? (static_cast<double>(crop.staff_lines.front()) - candidate.cy) / deg
                            : (candidate.cy - static_cast<double>(crop.staff_lines.back())) / deg;
        const headscan::PlacementDecision placement = headscan::evaluate_head_placement(
            hit.distance / deg, grid_step, gap_deg, weighted_ncc, options.noteheads);
        if (placement.placement_passed || placement.placement_check.trace) {
            const char* target = candidate.fill_kind == NoteHeadFill::kHollow ? "notehead.hollow"
                                                                              : "notehead.filled";
            raw_traces[raw_index].push_back(
                headscan::head_trace(placement.placement_check, target, crop.index, candidate.box));
        }
        if (hit.distance / deg > placement.tolerance_deg) {
            result.evidence.push_back(
                {detail::kEvidenceNoteheadOffStaff, candidate.box, 0.0, "notehead_off_staff"});
            continue;
        }
        NoteHeadPosition position =
            on_line ? NoteHeadPosition::kOnLine : NoteHeadPosition::kInSpace;
        const int line_index = on_line ? 2 + hit.index / 2 : -1;
        const int space_index = on_line ? -1 : 2 + (hit.index - 1) / 2;
        // 顶缘梁残片：候选框/最终框共用顶缘几何（谱表上方 + 距裁片顶 deg 距离 + 扁条）。
        if (top_edge_fragment(candidate.box, deg, crop.staff_lines.front())) {
            continue;
        }
        CandidateHead entry;
        entry.raw_index = static_cast<int>(raw_index);
        NoteHead& head = entry.head;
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
        if (candidate.extended) {
            // 扩展判定符头的 WZNCC/raw 分数进 evidence，便于复核相对门是否合理（M4 诊断）。
            char label[96];
            std::snprintf(label, sizeof(label), "raw=%.3f wz=%.3f", candidate.raw_ncc,
                          weighted_ncc);
            result.evidence.push_back(
                {detail::kEvidenceNoteheadScore, candidate.box, weighted_ncc, label});
            entry.score_evidence = result.evidence.size() - 1;
        }
        heads.push_back(std::move(entry));
    }

    if (!heads.empty()) {
        std::vector<double> widths;
        widths.reserve(heads.size());
        for (const CandidateHead& entry : heads) {
            widths.push_back(entry.head.width_deg);
        }
        dedup_noteheads(heads, median(widths), options.noteheads.dedup_dist_ratio, orphan_evidence);
    }

    std::sort(heads.begin(), heads.end(),
              [](const CandidateHead& left, const CandidateHead& right) {
                  if (left.head.cx != right.head.cx) {
                      return left.head.cx < right.head.cx;
                  }
                  return left.head.cy < right.head.cy;
              });
    std::vector<CandidateHead> shaped;
    shaped.reserve(heads.size());
    for (const CandidateHead& entry : heads) {
        NoteHead head = entry.head;
        if (!refine_head(ink_full, crop.staff_lines, deg, head)) {
            result.evidence.push_back(
                {detail::kEvidenceNoteheadFlatShape, head.box, 0.0, "notehead_flat_shape"});
            if (entry.score_evidence != kNoEvidence) {
                orphan_evidence.push_back(entry.score_evidence);
            }
            continue;
        }
        CandidateHead kept = entry;
        kept.head = head;
        shaped.push_back(std::move(kept));
    }
    filter_top_edge_fragments(crop, deg, shaped, result, orphan_evidence);
    // B6：按 raw 候选最终是否存活回填 trace.accepted；被去重/形状/顶缘淘汰的候选保留
    // accepted=false（供检查命中率与负样例统计）。只观测，不改任何接受/拒绝。
    std::vector<char> survived(raw.size(), 0);
    for (const CandidateHead& entry : shaped) {
        if (entry.raw_index >= 0 && static_cast<std::size_t>(entry.raw_index) < survived.size()) {
            survived[static_cast<std::size_t>(entry.raw_index)] = 1;
        }
    }
    for (std::size_t i = 0; i < raw_traces.size(); ++i) {
        const bool kept = survived[i] != 0;
        for (DecisionTrace& trace : raw_traces[i]) {
            trace.accepted = kept;
            if (!kept && trace.passed) {
                trace.reason += ";candidate_not_retained";
            }
            result.decision_trace.push_back(std::move(trace));
        }
    }
    result.noteheads.clear();
    result.noteheads.reserve(shaped.size());
    for (CandidateHead& entry : shaped) {
        result.noteheads.push_back(std::move(entry.head));
    }
    // 只保留存活符头对应的 notehead_score（accepted）；被拒/去重淘汰候选的分数证据删除。
    std::sort(orphan_evidence.begin(), orphan_evidence.end());
    orphan_evidence.erase(std::unique(orphan_evidence.begin(), orphan_evidence.end()),
                          orphan_evidence.end());
    for (auto it = orphan_evidence.rbegin(); it != orphan_evidence.rend(); ++it) {
        if (*it < result.evidence.size()) {
            result.evidence.erase(result.evidence.begin() + static_cast<std::ptrdiff_t>(*it));
        }
    }
    return std::move(result.noteheads);
}

} // namespace aiaomr::measure::detail::staff
