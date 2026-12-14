#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {
namespace {

// 行线的最小/最大 y（空时返回 {0.0, 0.0}）。
std::pair<double, double> line_span(const std::vector<float>& lines) {
    double top = 0.0;
    double bottom = 0.0;
    if (!lines.empty()) {
        top = *std::min_element(lines.begin(), lines.end());
        bottom = *std::max_element(lines.begin(), lines.end());
    }
    return {top, bottom};
}

// 内容行区带：谱表/TAB 行线范围按 deg 外扩，只用于 ratio 分母与位置分区（不整块 mask）。
struct ContentZone {
    double top{0.0};
    double bottom{0.0};
};

ContentZone content_zone(const std::vector<float>& staff_lines, const std::vector<float>& tab_lines,
                         double deg, int height) {
    const auto [staff_top, staff_bottom] = line_span(staff_lines);
    const auto [tab_top, tab_bottom] = line_span(tab_lines);
    const bool has_staff = !staff_lines.empty();
    const bool has_tab = !tab_lines.empty();
    ContentZone zone;
    zone.bottom = static_cast<double>(height);
    if (has_staff && has_tab) {
        zone.top = std::max(0.0, std::min(staff_top, tab_top) - kContentZoneStaffDeg * deg);
        zone.bottom = std::min(static_cast<double>(height),
                               std::max(staff_bottom, tab_bottom) + kContentZoneStaffDeg * deg);
    } else if (has_staff) {
        zone.top = std::max(0.0, staff_top - kContentZoneStaffDeg * deg);
        zone.bottom =
            std::min(static_cast<double>(height), staff_bottom + kContentZoneStaffDeg * deg);
    } else if (has_tab) {
        zone.top = std::max(0.0, tab_top - kContentZoneTabDeg * deg);
        zone.bottom = std::min(static_cast<double>(height), tab_bottom + kContentZoneTabDeg * deg);
    }
    return zone;
}

int detected_symbol_count(const StaffSymbols& symbols, const RestData& rests,
                          const MeasureData& data) {
    int count =
        static_cast<int>(symbols.noteheads.size()) + static_cast<int>(symbols.stems.size()) +
        static_cast<int>(symbols.beams.size()) + static_cast<int>(symbols.flags.size()) +
        static_cast<int>(symbols.connectors.size()) + static_cast<int>(symbols.slides.size()) +
        static_cast<int>(symbols.accidentals.size()) + static_cast<int>(symbols.dots.size()) +
        static_cast<int>(rests.rests.size());
    for (const Evidence& evidence : data.evidence) {
        if (is_tab_content_evidence(evidence)) {
            ++count;
        }
    }
    // accepted evidence 与 mask 同源；notehead_score 是 noteheads 中已计数救援符头的分数
    // 佐证，不重复计数（其余 accepted 证据当前无）。rejected/diagnostic 既不入 mask 也不计数。
    for (const Evidence& evidence : symbols.evidence) {
        if (evidence_explains_ink(evidence.kind) && evidence.kind != kEvidenceNoteheadScore) {
            ++count;
        }
    }
    for (const Evidence& evidence : rests.evidence) {
        if (evidence_explains_ink(evidence.kind)) {
            ++count;
        }
    }
    return count;
}

// 归一化指标所需的只读输入（内部 helper，参数打包只为可读）。
struct MetricsContext {
    const cv::Mat& ink;
    const cv::Mat& residual;
    const AuditMasks& masks;
    const StaffSymbols& symbols;
    const RestData& rests;
    const MeasureData& data;
    double deg{0.0};
    MaskStats mask_stats;
    int component_count{0};
};

void fill_normalized_metrics(const MetricsContext& context, CoverageAudit& audit) {
    const AuditMasks& masks = context.masks;
    // task-36 口径：分母只用内容墨迹/已检符号数，不用整页像素。
    // task-80：不再有 uncovered candidate/site，候选/标签/site 字段保持结构兼容但为 0。
    cv::Mat content_mask;
    cv::Mat hard_ui_header;
    cv::bitwise_or(masks.hard_structure, masks.ui, hard_ui_header);
    cv::bitwise_or(hard_ui_header, masks.header, hard_ui_header);
    cv::Mat hard_ui_header_inverse;
    cv::bitwise_not(hard_ui_header, hard_ui_header_inverse);
    cv::bitwise_and(context.ink, hard_ui_header_inverse, content_mask);
    cv::Mat symbol_ink;
    cv::bitwise_and(content_mask, masks.symbol_shape, symbol_ink);
    cv::Mat residual_content;
    cv::bitwise_and(context.residual, hard_ui_header_inverse, residual_content);
    const int symbol_ink_pixels = cv::countNonZero(symbol_ink);
    const int residual_ink_pixels = cv::countNonZero(residual_content);
    audit.metrics.residual_ink_pixels = residual_ink_pixels;
    audit.metrics.symbol_ink_pixels = symbol_ink_pixels;
    const int ink_denominator = residual_ink_pixels + symbol_ink_pixels;
    audit.metrics.unexplained_ink_rate =
        ink_denominator > 0 ? static_cast<double>(residual_ink_pixels) / ink_denominator : 0.0;
    audit.metrics.explained_coverage =
        ink_denominator > 0 ? static_cast<double>(symbol_ink_pixels) / ink_denominator : 0.0;
    audit.metrics.detected_symbol_count =
        detected_symbol_count(context.symbols, context.rests, context.data);
    // 候选/site 链路已删除：site 数、site_rate、site 面积、label/suppression 统计恒为 0。
    audit.metrics.candidates_removed = true;
    audit.metrics.site_count = 0;
    audit.metrics.site_rate_per_100_symbols = 0.0;
    audit.metrics.attachment_components = 0;
    audit.metrics.attachment_ratio = 0.0;
    audit.metrics.site_area_deg2_median = 0.0;
    audit.metrics.site_area_deg2_p90 = 0.0;
    audit.metrics.clipped_rate = 0.0;
    audit.metrics.by_label.clear();
    audit.metrics.suppressed_by.clear();
    audit.metrics.residual_components = std::max(0, context.component_count - 1);
    // mask 欠覆盖：symbol mask 邻域内、未被 symbol mask 解释的 ink 占比（像素级统计）。
    {
        const int near_px = std::max(1, static_cast<int>(std::lround(0.6 * context.deg)));
        cv::Mat near;
        cv::dilate(
            masks.symbol_shape, near,
            cv::getStructuringElement(cv::MORPH_RECT, cv::Size(near_px * 2 + 1, near_px * 2 + 1)));
        cv::Mat near_ink;
        cv::bitwise_and(near, content_mask, near_ink);
        cv::Mat symbol_inverse;
        cv::bitwise_not(masks.symbol_shape, symbol_inverse);
        cv::Mat undercovered;
        cv::bitwise_and(near_ink, symbol_inverse, undercovered);
        const int undercovered_pixels = cv::countNonZero(undercovered);
        audit.metrics.mask_undercover_rate = undercovered_pixels + symbol_ink_pixels > 0
                                                 ? static_cast<double>(undercovered_pixels) /
                                                       (undercovered_pixels + symbol_ink_pixels)
                                                 : 0.0;
    }
    audit.metrics.mask_coverage_hard = context.mask_stats.hard_ratio;
    audit.metrics.mask_coverage_soft = context.mask_stats.soft_ratio;
    audit.metrics.mask_coverage_symbol = context.mask_stats.symbol_ratio;
    audit.metrics.mask_coverage_ui = context.mask_stats.ui_ratio;
    audit.metrics.mask_coverage_header = context.mask_stats.header_ratio;
}

} // namespace

// 分母只用内容墨迹（valid_region ∩ ink），不用行区带面积：纸白会把比例稀释到 0，
// 让 kMaskSuspicious* 阈值永远不可达。
MaskStats compute_mask_stats(const cv::Mat& ink, const cv::Mat& valid_region,
                             const AuditMasks& masks) {
    MaskStats stats;
    cv::Mat valid_ink;
    cv::bitwise_and(ink, valid_region, valid_ink);
    const int ink_pixels = cv::countNonZero(valid_ink);
    if (ink_pixels <= 0) {
        return stats;
    }
    const auto ratio = [ink_pixels, &valid_ink](const cv::Mat& mask) {
        cv::Mat both;
        cv::bitwise_and(mask, valid_ink, both);
        return static_cast<double>(cv::countNonZero(both)) / ink_pixels;
    };
    stats.hard_ratio = ratio(masks.hard_structure);
    stats.soft_ratio = ratio(masks.soft_structure);
    stats.symbol_ratio = ratio(masks.symbol_shape);
    stats.ui_ratio = ratio(masks.ui);
    stats.header_ratio = ratio(masks.header);
    return stats;
}

CoverageStats compute_coverage_metrics(const cv::Mat& ink, const AuditMasks& masks,
                                       const CropFrame& frame, const StaffSymbols& symbols,
                                       const RestData& rests, const MeasureData& data, double deg,
                                       CoverageAudit& audit) {
    const int width = ink.cols;
    const int height = ink.rows;

    // explained = hard ∪ symbol ∪ ui ∪ header；soft 只做降权/adjacent 标记，不删除像素。
    cv::Mat explained = cv::Mat::zeros(ink.size(), CV_8U);
    cv::bitwise_or(masks.hard_structure, masks.symbol_shape, explained);
    cv::bitwise_or(explained, masks.ui, explained);
    cv::bitwise_or(explained, masks.header, explained);
    cv::Mat residual;
    cv::Mat explained_inverse;
    cv::bitwise_not(explained, explained_inverse);
    cv::bitwise_and(ink, explained_inverse, residual);

    // 行区带（ratio 分母）与有效字形墨迹：行区带内、去掉 hard mask（谱线/边界）。
    const ContentZone zone = content_zone(frame.staff_lines, frame.tab_lines, deg, height);
    cv::Mat valid_region = cv::Mat::zeros(ink.size(), CV_8U);
    cv::rectangle(valid_region, cv::Point(0, static_cast<int>(zone.top)),
                  cv::Point(width - 1, static_cast<int>(zone.bottom)), 255, -1);
    cv::Mat valid_ink;
    cv::Mat hard_inverse;
    cv::bitwise_not(masks.hard_structure, hard_inverse);
    cv::bitwise_and(ink, valid_region, valid_ink);
    cv::bitwise_and(valid_ink, hard_inverse, valid_ink);
    CoverageStats coverage;
    coverage.valid_pixels = cv::countNonZero(valid_ink);
    cv::bitwise_and(residual, valid_region, residual);
    coverage.residual_pixels = cv::countNonZero(residual);
    audit.uncovered_ink_ratio =
        coverage.valid_pixels > 0
            ? static_cast<double>(coverage.residual_pixels) / coverage.valid_pixels
            : 0.0;
    coverage.mask_stats = compute_mask_stats(ink, valid_region, masks);

    // 残差连通域：只统计像素/连通域数量，不生成 candidate/site。
    cv::Mat labels;
    cv::Mat component_stats;
    cv::Mat centroids;
    const int component_count =
        cv::connectedComponentsWithStats(residual, labels, component_stats, centroids, 8);
    const MetricsContext context{
        ink, residual, masks, symbols, rests, data, deg, coverage.mask_stats, component_count};
    fill_normalized_metrics(context, audit);
    return coverage;
}

} // namespace aiaomr::measure::detail
