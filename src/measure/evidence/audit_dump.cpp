// measure 残差审计导出：<dir>/audit.json（schema_version=1，cells 按 index 稳定排序）。
// 只读观测数据，不参与任何判定；固定字段、同输入两跑逐字节一致。
#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/json_number.hpp"

#include "../internal.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace aiaomr::measure {
namespace {

std::string guess_name(ResidualGuess guess) {
    return std::string(residual_guess_name(guess));
}

}  // namespace

common::Json to_json(const CoverageAudit& audit) {
    common::Json cell;
    cell["index"] = audit.index;
    cell["uncovered_ink_ratio"] = common::json_number(audit.uncovered_ink_ratio);
    common::Json candidates = common::Json::array();
    for (const ResidualCandidate& candidate : audit.candidates) {
        common::Json node;
        node["bbox"] = common::rect_to_json(candidate.box);
        node["area"] = candidate.area;
        node["ink_ratio"] = common::json_number(candidate.ink_ratio);
        node["guess"] = guess_name(candidate.guess);
        common::Json labels = common::Json::array();
        for (const std::string& label : candidate.labels) {
            labels.push_back(label);
        }
        node["labels"] = std::move(labels);
        candidates.push_back(std::move(node));
    }
    cell["candidates"] = std::move(candidates);
    common::Json metrics;
    metrics["unexplained_ink_rate"] = common::json_number(audit.metrics.unexplained_ink_rate);
    metrics["site_rate_per_100_symbols"] =
        common::json_number(audit.metrics.site_rate_per_100_symbols);
    metrics["attachment_ratio"] = common::json_number(audit.metrics.attachment_ratio);
    metrics["explained_coverage"] = common::json_number(audit.metrics.explained_coverage);
    common::Json mask;
    mask["hard"] = common::json_number(audit.metrics.mask_coverage_hard);
    mask["soft"] = common::json_number(audit.metrics.mask_coverage_soft);
    mask["symbol"] = common::json_number(audit.metrics.mask_coverage_symbol);
    mask["ui"] = common::json_number(audit.metrics.mask_coverage_ui);
    mask["header"] = common::json_number(audit.metrics.mask_coverage_header);
    metrics["mask_coverage"] = std::move(mask);
    metrics["site_area_deg2_median"] = common::json_number(audit.metrics.site_area_deg2_median);
    metrics["site_area_deg2_p90"] = common::json_number(audit.metrics.site_area_deg2_p90);
    metrics["residual_ink_pixels"] = audit.metrics.residual_ink_pixels;
    metrics["symbol_ink_pixels"] = audit.metrics.symbol_ink_pixels;
    metrics["attachment_components"] = audit.metrics.attachment_components;
    metrics["residual_components"] = audit.metrics.residual_components;
    metrics["site_count"] = audit.metrics.site_count;
    metrics["detected_symbol_count"] = audit.metrics.detected_symbol_count;
    metrics["clipped_rate"] = common::json_number(audit.metrics.clipped_rate);
    metrics["mask_undercover_rate"] = common::json_number(audit.metrics.mask_undercover_rate);
    common::Json by_label;
    for (const auto& [label, count] : audit.metrics.by_label) {
        by_label[label] = count;
    }
    metrics["by_label"] = std::move(by_label);
    common::Json suppressed_by;
    for (const auto& [reason, count] : audit.metrics.suppressed_by) {
        suppressed_by[reason] = count;
    }
    metrics["suppressed_by"] = std::move(suppressed_by);
    metrics["candidates_removed"] = audit.metrics.candidates_removed;
    cell["metrics"] = std::move(metrics);
    common::Json warnings = common::Json::array();
    for (const Warning& warning : audit.warnings) {
        warnings.push_back(detail::warning_json(warning));
    }
    cell["warnings"] = std::move(warnings);
    return cell;
}

common::Json to_json_audits(const MeasureResult& result) {
    common::Json root;
    root["schema_version"] = 1;
    root["layer"] = "measure";
    // 序列化适配：从 cells 里只挑有残差审计子结果的格子，按各自 index 稳定排序，
    // 仍按旧键 cells 写出，保证 audit.json 逐字节不变。
    std::vector<const CoverageAudit*> sorted;
    sorted.reserve(result.cells.size());
    for (const MeasureCell& cell : result.cells) {
        if (cell.audit.has_value()) {
            sorted.push_back(&*cell.audit);
        }
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const CoverageAudit* left, const CoverageAudit* right) {
                         return left->index < right->index;
                     });
    common::Json cells = common::Json::array();
    int cells_with_candidates = 0;
    int candidate_total = 0;
    int warning_total = 0;
    for (const CoverageAudit* audit : sorted) {
        if (!audit->candidates.empty()) {
            ++cells_with_candidates;
        }
        candidate_total += static_cast<int>(audit->candidates.size());
        warning_total += static_cast<int>(audit->warnings.size());
        cells.push_back(to_json(*audit));
    }
    root["cells"] = std::move(cells);
    common::Json summary;
    summary["candidates_removed"] = true;  // task-80：candidates 恒空，勿把 0 当“无漏检”
    summary["candidate_total"] = candidate_total;
    summary["cells"] = static_cast<int>(sorted.size());
    int residual_ink_total = 0;
    int symbol_ink_total = 0;
    int attachment_components_total = 0;
    int residual_components_total = 0;
    int sites_total = 0;
    int symbols_total = 0;
    double mask_sum[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
    for (const CoverageAudit* audit : sorted) {
        residual_ink_total += audit->metrics.residual_ink_pixels;
        symbol_ink_total += audit->metrics.symbol_ink_pixels;
        attachment_components_total += audit->metrics.attachment_components;
        residual_components_total += audit->metrics.residual_components;
        sites_total += audit->metrics.site_count;
        symbols_total += audit->metrics.detected_symbol_count;
        mask_sum[0] += audit->metrics.mask_coverage_hard;
        mask_sum[1] += audit->metrics.mask_coverage_soft;
        mask_sum[2] += audit->metrics.mask_coverage_symbol;
        mask_sum[3] += audit->metrics.mask_coverage_ui;
        mask_sum[4] += audit->metrics.mask_coverage_header;
    }
    const int ink_total = residual_ink_total + symbol_ink_total;
    summary["residual_ink_pixels"] = residual_ink_total;
    summary["symbol_ink_pixels"] = symbol_ink_total;
    summary["unexplained_ink_rate"] = common::json_number(
        ink_total > 0 ? static_cast<double>(residual_ink_total) / ink_total : 0.0);
    summary["sites_total"] = sites_total;
    summary["detected_symbols_total"] = symbols_total;
    summary["site_rate_per_100_symbols"] = common::json_number(
        symbols_total > 0 ? 100.0 * static_cast<double>(sites_total) / symbols_total : 0.0);
    summary["attachment_components_total"] = attachment_components_total;
    summary["residual_components_total"] = residual_components_total;
    const int attachment_denominator =
        attachment_components_total + residual_components_total;
    summary["attachment_ratio"] = common::json_number(
        attachment_denominator > 0
            ? static_cast<double>(attachment_components_total) / attachment_denominator
            : 0.0);
    summary["explained_coverage"] = common::json_number(
        ink_total > 0 ? static_cast<double>(symbol_ink_total) / ink_total : 0.0);
    const double cell_count = static_cast<double>(std::max<std::size_t>(1, sorted.size()));
    common::Json mask_summary;
    mask_summary["hard"] = common::json_number(mask_sum[0] / cell_count);
    mask_summary["soft"] = common::json_number(mask_sum[1] / cell_count);
    mask_summary["symbol"] = common::json_number(mask_sum[2] / cell_count);
    mask_summary["ui"] = common::json_number(mask_sum[3] / cell_count);
    mask_summary["header"] = common::json_number(mask_sum[4] / cell_count);
    summary["mask_coverage_mean"] = std::move(mask_summary);
    std::map<std::string, int> by_label_total;
    int clipped_sites_total = 0;
    for (const CoverageAudit* audit : sorted) {
        for (const auto& [label, count] : audit->metrics.by_label) {
            by_label_total[label] += count;
        }
        clipped_sites_total += static_cast<int>(std::lround(
            audit->metrics.clipped_rate * static_cast<double>(audit->metrics.site_count)));
    }
    common::Json by_label_summary;
    for (const auto& [label, count] : by_label_total) {
        by_label_summary[label] = count;
    }
    summary["by_label"] = std::move(by_label_summary);
    std::map<std::string, int> suppressed_total;
    for (const CoverageAudit* audit : sorted) {
        for (const auto& [reason, count] : audit->metrics.suppressed_by) {
            suppressed_total[reason] += count;
        }
    }
    common::Json suppressed_summary;
    for (const auto& [reason, count] : suppressed_total) {
        suppressed_summary[reason] = count;
    }
    summary["suppressed_by"] = std::move(suppressed_summary);
    summary["clipped_rate"] = common::json_number(
        sites_total > 0 ? static_cast<double>(clipped_sites_total) / sites_total : 0.0);
    summary["cells_with_candidates"] = cells_with_candidates;
    summary["candidate_total"] = candidate_total;
    summary["warning_total"] = warning_total;
    root["summary"] = std::move(summary);
    return root;
}

common::Result<void> dump_audits(const MeasureResult& result, const common::DumpOptions& options) {
    if (!options.json) {
        return {};
    }
    return common::write_json_file(options.dir / "audit.json", to_json_audits(result));
}

}  // namespace aiaomr::measure
