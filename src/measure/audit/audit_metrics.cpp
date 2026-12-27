#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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
        static_cast<int>(symbols.slide_pairs.size()) +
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

// 归一化指标：把原实现的 4 组整帧图（hard_ui_header/inverse、content_mask、symbol_ink、
// residual_content、near/near_ink/symbol_inverse/undercovered）收敛成两遍按像素统计。
// 所有 mask 与 ink 值均为 0/255，逐像素位运算与 countNonZero 口径与旧实现逐位相同。
void fill_normalized_metrics(const MetricsContext& context, CoverageAudit& audit) {
    const AuditMasks& masks = context.masks;
    const cv::Mat& hard = masks.hard_structure;
    const cv::Mat& ui = masks.ui;
    const cv::Mat& header = masks.header;
    const cv::Mat& symbol = masks.symbol_shape;
    const int width = context.ink.cols;
    const int height = context.ink.rows;
    long long symbol_ink_pixels = 0;
    long long residual_ink_pixels = 0;
    for (int y = 0; y < height; ++y) {
        const uint8_t* ink_row = context.ink.ptr<uint8_t>(y);
        const uint8_t* residual_row = context.residual.ptr<uint8_t>(y);
        const uint8_t* hard_row = hard.ptr<uint8_t>(y);
        const uint8_t* ui_row = ui.ptr<uint8_t>(y);
        const uint8_t* header_row = header.ptr<uint8_t>(y);
        const uint8_t* symbol_row = symbol.ptr<uint8_t>(y);
        for (int x = 0; x < width; ++x) {
            if ((hard_row[x] | ui_row[x] | header_row[x]) != 0) {
                continue;
            }
            if (ink_row[x] != 0 && symbol_row[x] != 0) {
                ++symbol_ink_pixels;
            }
            if (residual_row[x] != 0) {
                ++residual_ink_pixels;
            }
        }
    }
    audit.metrics.residual_ink_pixels = static_cast<int>(residual_ink_pixels);
    audit.metrics.symbol_ink_pixels = static_cast<int>(symbol_ink_pixels);
    const long long ink_denominator = residual_ink_pixels + symbol_ink_pixels;
    audit.metrics.unexplained_ink_rate =
        ink_denominator > 0
            ? static_cast<double>(residual_ink_pixels) / static_cast<double>(ink_denominator)
            : 0.0;
    audit.metrics.explained_coverage =
        ink_denominator > 0
            ? static_cast<double>(symbol_ink_pixels) / static_cast<double>(ink_denominator)
            : 0.0;
    audit.metrics.detected_symbol_count =
        detected_symbol_count(context.symbols, context.rests, context.data);
    audit.metrics.residual_components = std::max(0, context.component_count - 1);
    // mask 欠覆盖：symbol mask 邻域内、未被 symbol mask 解释的 ink 占比（像素级统计）。
    {
        const int near_px = std::max(1, static_cast<int>(std::lround(0.6 * context.deg)));
        cv::Mat near;
        cv::dilate(
            symbol, near,
            cv::getStructuringElement(cv::MORPH_RECT, cv::Size(near_px * 2 + 1, near_px * 2 + 1)));
        long long undercovered_pixels = 0;
        for (int y = 0; y < height; ++y) {
            const uint8_t* ink_row = context.ink.ptr<uint8_t>(y);
            const uint8_t* near_row = near.ptr<uint8_t>(y);
            const uint8_t* hard_row = hard.ptr<uint8_t>(y);
            const uint8_t* ui_row = ui.ptr<uint8_t>(y);
            const uint8_t* header_row = header.ptr<uint8_t>(y);
            const uint8_t* symbol_row = symbol.ptr<uint8_t>(y);
            for (int x = 0; x < width; ++x) {
                if ((hard_row[x] | ui_row[x] | header_row[x]) != 0) {
                    continue;
                }
                if (ink_row[x] != 0 && near_row[x] != 0 && symbol_row[x] == 0) {
                    ++undercovered_pixels;
                }
            }
        }
        audit.metrics.mask_undercover_rate = undercovered_pixels + symbol_ink_pixels > 0
                                                 ? static_cast<double>(undercovered_pixels) /
                                                       (static_cast<double>(undercovered_pixels) +
                                                        static_cast<double>(symbol_ink_pixels))
                                                 : 0.0;
    }
    audit.metrics.mask_coverage_hard = context.mask_stats.hard_ratio;
    audit.metrics.mask_coverage_soft = context.mask_stats.soft_ratio;
    audit.metrics.mask_coverage_symbol = context.mask_stats.symbol_ratio;
    audit.metrics.mask_coverage_ui = context.mask_stats.ui_ratio;
    audit.metrics.mask_coverage_header = context.mask_stats.header_ratio;
}

} // namespace

CoverageStats compute_coverage_metrics(const cv::Mat& ink, const AuditMasks& masks,
                                       const CropFrame& frame, const StaffSymbols& symbols,
                                       const RestData& rests, const MeasureData& data, double deg,
                                       CoverageAudit& audit) {
    const int width = ink.cols;
    const int height = ink.rows;
    CoverageStats coverage;
    // 行区带（ratio 分母）：旧实现是 valid_region 整行带（rectangle y0..y1 取整后夹到图像、
    // 含上下界）。这里直接按行区间统计，不再建 valid_region / hard_inverse / valid_ink 三张图。
    const ContentZone zone = content_zone(frame.staff_lines, frame.tab_lines, deg, height);
    const int y0 = static_cast<int>(zone.top);
    const int y1 = static_cast<int>(zone.bottom);
    const int row_begin = std::max(0, std::min(y0, height));
    const int row_end = std::min(height - 1, y1);
    // 残差图（后面给残差连通域计数用）：(row 区间内) ink & ~(hard|symbol|ui|header)，
    // 区间外保持 0 —— 与旧实现 residual = ink & ~explained 再 &= valid_region 逐位相同。
    cv::Mat residual = cv::Mat::zeros(ink.size(), CV_8U);
    const cv::Mat& hard = masks.hard_structure;
    const cv::Mat& soft = masks.soft_structure;
    const cv::Mat& symbol = masks.symbol_shape;
    const cv::Mat& ui = masks.ui;
    const cv::Mat& header = masks.header;
    long long valid_pixels = 0;
    long long residual_pixels = 0;
    long long ink_pixels = 0;
    long long mask_hits[5] = {0, 0, 0, 0, 0};
    for (int y = row_begin; y <= row_end; ++y) {
        const uint8_t* ink_row = ink.ptr<uint8_t>(y);
        uint8_t* residual_row = residual.ptr<uint8_t>(y);
        const uint8_t* hard_row = hard.ptr<uint8_t>(y);
        const uint8_t* soft_row = soft.ptr<uint8_t>(y);
        const uint8_t* symbol_row = symbol.ptr<uint8_t>(y);
        const uint8_t* ui_row = ui.ptr<uint8_t>(y);
        const uint8_t* header_row = header.ptr<uint8_t>(y);
        for (int x = 0; x < width; ++x) {
            const uint8_t value = ink_row[x];
            if (value == 0) {
                continue;
            }
            ++ink_pixels;
            const bool on_hard = hard_row[x] != 0;
            if (on_hard) {
                ++mask_hits[0];
            } else {
                ++valid_pixels;
            }
            if (soft_row[x] != 0) {
                ++mask_hits[1];
            }
            if (symbol_row[x] != 0) {
                ++mask_hits[2];
            }
            if (ui_row[x] != 0) {
                ++mask_hits[3];
            }
            if (header_row[x] != 0) {
                ++mask_hits[4];
            }
            if (!on_hard && symbol_row[x] == 0 && ui_row[x] == 0 && header_row[x] == 0) {
                residual_row[x] = value;
                ++residual_pixels;
            }
        }
    }
    coverage.valid_pixels = static_cast<int>(valid_pixels);
    coverage.residual_pixels = static_cast<int>(residual_pixels);
    audit.uncovered_ink_ratio =
        valid_pixels > 0 ? static_cast<double>(residual_pixels) / static_cast<double>(valid_pixels)
                         : 0.0;
    if (ink_pixels > 0) {
        const double denominator = static_cast<double>(ink_pixels);
        coverage.mask_stats.hard_ratio = static_cast<double>(mask_hits[0]) / denominator;
        coverage.mask_stats.soft_ratio = static_cast<double>(mask_hits[1]) / denominator;
        coverage.mask_stats.symbol_ratio = static_cast<double>(mask_hits[2]) / denominator;
        coverage.mask_stats.ui_ratio = static_cast<double>(mask_hits[3]) / denominator;
        coverage.mask_stats.header_ratio = static_cast<double>(mask_hits[4]) / denominator;
    }
    // 残差连通域：只统计分量数量；用 NoOp stats 的 connectedComponents（不再累计质心/stats）。
    cv::Mat labels;
    const int component_count = cv::connectedComponents(residual, labels, 8);
    const MetricsContext context{
        ink, residual, masks, symbols, rests, data, deg, coverage.mask_stats, component_count};
    fill_normalized_metrics(context, audit);
    return coverage;
}

} // namespace aiaomr::measure::detail
