#include "aiaomr/measure/api.hpp"

#include "../internal.hpp"

// A2 汇总单源：TAB 计数沿用 tab/geometry.cpp 的 detail::summarize（cells 唯一真源、只统计有
// TAB 子结果的格），这里补齐 rest/failure/audit_warning 计数；measure.json 与 CLI
// measure.done 都只消费这一份，不再各写一套循环。

namespace aiaomr::measure {

MeasureSummary summarize(const MeasureResult& result) {
    const detail::ResultSummary base = detail::summarize(result);
    MeasureSummary summary;
    summary.cells = base.cells;
    summary.columns = base.columns;
    summary.notes = base.notes;
    summary.abstained = base.abstained;
    for (const MeasureCell& cell : result.cells) {
        if (cell.rests.has_value()) {
            summary.rests += static_cast<int>(cell.rests->rests.size());
        }
        if (cell.audit.has_value()) {
            summary.audit_warnings += static_cast<int>(cell.audit->warnings.size());
        }
        for (const CellFailure& failure : cell.failures) {
            if (failure.stage == "measure") {
                ++summary.failures;
            }
        }
    }
    return summary;
}

common::Json cell_failures_json(const MeasureResult& result) {
    common::Json array = common::Json::array();
    for (const MeasureCell& cell : result.cells) {
        for (const CellFailure& failure : cell.failures) {
            array.push_back(common::Json{{"index", failure.index},
                                         {"stage", failure.stage},
                                         {"code", failure.code},
                                         {"message", failure.message}});
        }
    }
    return array;
}

} // namespace aiaomr::measure
