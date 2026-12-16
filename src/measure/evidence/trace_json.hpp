#pragma once

// B6：decision trace 序列化（只观测）。独立写 <dir>/head_decision_trace.json 与
// <dir>/rest_decision_trace.json（schema_version=1），不改 staff.json / rests.json 的字段与字节。
// B6-2：顶层 rule_budgets 声明每条保留 rescue/override 的观测预算（只监控、enforced=false）；
// 不改默认判定。只允许 measure 层内 include。

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// B6-2：保留规则的观测预算（不是判定门）。budget_per_page 取 canonical trace 证据
// （dev4 + holdout4 + wave14 当前 exe + perturb109）中每页 attempts 的 observed_max；
// enforced=false 表示只观测、不截断、不改 accept/reject。无结构上界时用 observed_max，
// 不用手调常数或样本特判；收紧留给后续 C3/B1。
struct RuleBudgetDeclaration {
    const char* scope;
    const char* rule_id;
    int budget_per_page;
    const char* budget_source;
    bool enforced;
};

inline constexpr RuleBudgetDeclaration kRuleBudgetDeclarations[] = {
    {"head", "head.override.offstaff_tolerance", 679,
     "observed_max(dev4+holdout4+wave14+perturb109)", false},
    {"head", "head.rescue.hollow_coverage_narrow", 55,
     "observed_max(dev4+holdout4+wave14+perturb109)", false},
    {"head", "head.rescue.hollow_gate", 75, "observed_max(dev4+holdout4+wave14+perturb109)", false},
    {"head", "head.rescue.solid_interior", 24326, "observed_max(dev4+holdout4+wave14+perturb109)",
     false},
    {"head", "head.rescue.solid_offstaff", 6241, "observed_max(dev4+holdout4+wave14+perturb109)",
     false},
    {"head", "head.rescue.whole_note_geometry", 19, "observed_max(dev4+holdout4+wave14+perturb109)",
     false},
    {"rest", "rest.override.tab_unavailable", 1, "observed_max(dev4+holdout4+wave14+perturb109)",
     false},
    {"rest", "rest.template.extra_hook_gate", 342, "observed_max(dev4+holdout4+wave14+perturb109)",
     false},
};

// 该 scope 的保留规则预算声明（rule_id 稳定排序；只有保留规则，删除规则不出现）。
inline common::Json rule_budgets_json(std::string_view scope) {
    common::Json budgets = common::Json::array();
    for (const RuleBudgetDeclaration& rule : kRuleBudgetDeclarations) {
        if (scope != rule.scope) {
            continue;
        }
        budgets.push_back(common::Json{{"rule_id", rule.rule_id},
                                       {"budget_per_page", rule.budget_per_page},
                                       {"budget_source", rule.budget_source},
                                       {"enforced", rule.enforced}});
    }
    return budgets;
}

// 单条 trace 字段固定：rule_id/rule/scope/target/evidence/rescue_kind/score/threshold/
// passed/accepted/reason/cell/page；按候选框（[x,y,w,h]，裁片像素）写入 box（无则省略）。
inline common::Json decision_trace_entry_json(const DecisionTrace& trace) {
    common::Json node;
    node["rule_id"] = trace.rule_id;
    node["rule"] = trace.rule;
    node["scope"] = trace.scope;
    node["target"] = trace.target;
    node["evidence"] = trace.evidence;
    node["rescue_kind"] = trace.rescue_kind;
    node["score"] = common::json_number(trace.score);
    node["threshold"] = common::json_number(trace.threshold);
    node["passed"] = trace.passed;
    node["accepted"] = trace.accepted;
    node["reason"] = trace.reason;
    node["cell"] = trace.cell;
    node["page"] = trace.page;
    if (trace.box.has_value()) {
        node["box"] = common::rect_size_to_json(trace.box.value());
    }
    return node;
}

// 组装 trace 文件：cells 只含非空 trace，按调用方给定的 index 升序；summary 给计数。
inline common::Json
decision_trace_file_json(std::string_view scope, const std::vector<int>& indexes,
                         const std::vector<const std::vector<DecisionTrace>*>& traces) {
    common::Json cells = common::Json::array();
    int cell_count = 0;
    int entries = 0;
    for (std::size_t i = 0; i < traces.size(); ++i) {
        if (traces[i] == nullptr || traces[i]->empty()) {
            continue;
        }
        common::Json items = common::Json::array();
        for (const DecisionTrace& trace : *traces[i]) {
            items.push_back(decision_trace_entry_json(trace));
            ++entries;
        }
        cells.push_back(common::Json{{"index", indexes[i]}, {"decision_trace", std::move(items)}});
        ++cell_count;
    }
    common::Json file;
    file["schema_version"] = 1;
    file["layer"] = "measure";
    file["scope"] = std::string(scope);
    file["summary"] = common::Json{{"cells", cell_count}, {"trace_entries", entries}};
    file["rule_budgets"] = rule_budgets_json(scope);
    file["cells"] = std::move(cells);
    return file;
}

} // namespace aiaomr::measure::detail
