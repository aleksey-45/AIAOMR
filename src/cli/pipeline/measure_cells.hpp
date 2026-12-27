#pragma once

// CLI 内部：measure 阶段调用与失败诊断映射（A2）。业务编排（多小节休止/无 TAB/audit
// 调度/逐格失败占位/相邻对）已下沉到 measure public API；CLI 只做 skeleton view-only
// 字段的显式投影、失败项 → stderr 映射与汇总事件数据。
#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {

// A2/A4 过渡：从窗口 measures 显式投影每格参与决策的字段（time_*/multi_rest_count），
// 让 measure 层不直接读这些 view-only 字段；顺序与 measures 一致。
std::vector<measure::MeasureCellInput>
measure_cell_inputs(std::span<const skeleton::MeasureCrop> measures);

// 失败项按格序映射到 stderr；格式与旧 report_cell_failure 一致：
// "aiaomr: <stage>: cell <index>: <code>: <message>"。
void report_cell_failures(const std::vector<measure::CellFailure>& failures);

// A2：调用 measure::read_measure_cells（编排在 measure 层），把逐格失败映射到 stderr。
common::Result<measure::MeasureResult>
read_measure_stage_cells(const skeleton::ScoreMeta& meta, const skeleton::MeasureCropWindow& window,
                         const measure::MeasureCellsOptions& options,
                         std::span<const measure::StaffSymbols> staff_symbols);

} // namespace aiaomr::cli
