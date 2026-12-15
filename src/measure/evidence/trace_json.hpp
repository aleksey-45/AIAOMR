#pragma once

// B6：decision trace 序列化（只观测）。独立写 <dir>/head_decision_trace.json 与
// <dir>/rest_decision_trace.json（schema_version=1），不改 staff.json / rests.json 的字段与字节。
// 只允许 measure 层内 include。

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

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
    file["cells"] = std::move(cells);
    return file;
}

} // namespace aiaomr::measure::detail
