// measure 残差审计导出：<dir>/audit.json（schema_version=1，cells 按 index 稳定排序）。
// 只读观测数据，不参与任何判定；固定字段、同输入两跑逐字节一致。
#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace aiaomr::measure {
namespace {

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

common::Json warning_json(const Warning& warning) {
    common::Json item;
    item["code"] = warning.code;
    item["message"] = warning.message;
    if (warning.where.has_value()) {
        item["where"] = rect_json(*warning.where);
    } else {
        item["where"] = nullptr;
    }
    return item;
}

std::string guess_name(ResidualGuess guess) {
    return std::string(residual_guess_name(guess));
}

}  // namespace

common::Json to_json(const CoverageAudit& audit) {
    common::Json cell;
    cell["index"] = audit.index;
    cell["uncovered_ink_ratio"] = audit.uncovered_ink_ratio;
    common::Json candidates = common::Json::array();
    for (const ResidualCandidate& candidate : audit.candidates) {
        common::Json node;
        node["bbox"] = rect_json(candidate.box);
        node["area"] = candidate.area;
        node["ink_ratio"] = candidate.ink_ratio;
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
    metrics["unexplained_ink_rate"] = audit.metrics.unexplained_ink_rate;
    metrics["site_rate_per_100_symbols"] = audit.metrics.site_rate_per_100_symbols;
    metrics["attachment_ratio"] = audit.metrics.attachment_ratio;
    metrics["explained_coverage"] = audit.metrics.explained_coverage;
    common::Json mask;
    mask["hard"] = audit.metrics.mask_coverage_hard;
    mask["soft"] = audit.metrics.mask_coverage_soft;
    mask["symbol"] = audit.metrics.mask_coverage_symbol;
    mask["ui"] = audit.metrics.mask_coverage_ui;
    mask["header"] = audit.metrics.mask_coverage_header;
    metrics["mask_coverage"] = std::move(mask);
    metrics["site_area_deg2_median"] = audit.metrics.site_area_deg2_median;
    metrics["site_area_deg2_p90"] = audit.metrics.site_area_deg2_p90;
    metrics["residual_ink_pixels"] = audit.metrics.residual_ink_pixels;
    metrics["symbol_ink_pixels"] = audit.metrics.symbol_ink_pixels;
    metrics["attachment_components"] = audit.metrics.attachment_components;
    metrics["residual_components"] = audit.metrics.residual_components;
    metrics["site_count"] = audit.metrics.site_count;
    metrics["detected_symbol_count"] = audit.metrics.detected_symbol_count;
    metrics["clipped_rate"] = audit.metrics.clipped_rate;
    metrics["mask_undercover_rate"] = audit.metrics.mask_undercover_rate;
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
        warnings.push_back(warning_json(warning));
    }
    cell["warnings"] = std::move(warnings);
    return cell;
}

common::Json to_json_audits(const std::vector<CoverageAudit>& audits) {
    common::Json root;
    root["schema_version"] = 1;
    root["layer"] = "measure";
    std::vector<const CoverageAudit*> sorted;
    sorted.reserve(audits.size());
    for (const CoverageAudit& audit : audits) {
        sorted.push_back(&audit);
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
    summary["unexplained_ink_rate"] =
        ink_total > 0 ? static_cast<double>(residual_ink_total) / ink_total : 0.0;
    summary["sites_total"] = sites_total;
    summary["detected_symbols_total"] = symbols_total;
    summary["site_rate_per_100_symbols"] =
        symbols_total > 0 ? 100.0 * static_cast<double>(sites_total) / symbols_total : 0.0;
    summary["attachment_components_total"] = attachment_components_total;
    summary["residual_components_total"] = residual_components_total;
    const int attachment_denominator =
        attachment_components_total + residual_components_total;
    summary["attachment_ratio"] =
        attachment_denominator > 0
            ? static_cast<double>(attachment_components_total) / attachment_denominator
            : 0.0;
    summary["explained_coverage"] =
        ink_total > 0 ? static_cast<double>(symbol_ink_total) / ink_total : 0.0;
    const double cell_count = static_cast<double>(std::max<std::size_t>(1, sorted.size()));
    common::Json mask_summary;
    mask_summary["hard"] = mask_sum[0] / cell_count;
    mask_summary["soft"] = mask_sum[1] / cell_count;
    mask_summary["symbol"] = mask_sum[2] / cell_count;
    mask_summary["ui"] = mask_sum[3] / cell_count;
    mask_summary["header"] = mask_sum[4] / cell_count;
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
    summary["clipped_rate"] =
        sites_total > 0 ? static_cast<double>(clipped_sites_total) / sites_total : 0.0;
    summary["cells_with_candidates"] = cells_with_candidates;
    summary["candidate_total"] = candidate_total;
    summary["warning_total"] = warning_total;
    root["summary"] = std::move(summary);
    return root;
}

void dump_audits(const std::vector<CoverageAudit>& audits,
                 const common::DumpOptions& options) {
    if (!options.json) {
        return;
    }
    std::error_code ignored;
    std::filesystem::create_directories(options.dir, ignored);
    const std::filesystem::path path = options.dir / "audit.json";
    std::FILE* file = std::fopen(path.string().c_str(), "wb");
    if (file == nullptr) {
        return;
    }
    const std::string text = common::write_json_string(to_json_audits(audits)) + "\n";
    std::fwrite(text.data(), 1, text.size(), file);
    std::fclose(file);
}

}  // namespace aiaomr::measure
