#include "staff_stage.hpp"

#include <utility>
#include <vector>

#include "measure_cells.hpp"

namespace aiaomr::cli {

StaffStageResult read_staff_stage(const skeleton::SkeletonResult& skeleton) {
    StaffStageResult stage;
    // A2：多小节休止格跳过、逐格失败 warning、staff 行选择、显式相邻对跨小节弧都在
    // measure::read_staff_cells；CLI 只投影输入、映射失败诊断与耗时。
    const std::vector<measure::MeasureCellInput> inputs = measure_cell_inputs(skeleton);
    auto read = measure::read_staff_cells(skeleton.measures, inputs);
    if (!read) {
        stage.error = read.error();
        return stage;
    }
    measure::StaffReadResult result = read.take();
    report_cell_failures(result.failures);
    stage.symbols = std::move(result.symbols);
    stage.cell_ms = std::move(result.cell_ms);
    return stage;
}

} // namespace aiaomr::cli
