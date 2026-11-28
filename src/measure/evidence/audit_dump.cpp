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
        candidates.push_back(std::move(node));
    }
    cell["candidates"] = std::move(candidates);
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
    summary["cells"] = static_cast<int>(sorted.size());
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
