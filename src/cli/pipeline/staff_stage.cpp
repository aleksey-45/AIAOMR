#include "staff_stage.hpp"

#include <utility>
#include <vector>

#include "measure_cells.hpp"

namespace aiaomr::cli {

StaffStageResult read_staff_stage(const skeleton::ScoreMeta& meta,
                                  const skeleton::MeasureCropWindow& window) {
    StaffStageResult stage;
    // A2/A12-2：多小节跳过/失败 warning/行选择/相邻对弧都在 measure::read_staff_cells（内部
    // 投影 MeasureInput/MeasureNeighbor）；CLI 只投影本窗口 cell inputs、映射失败与耗时。
    // 相邻对补检只在同页同 system 内，窗口按页边界切，不切开任何同页相邻对。
    const std::vector<measure::MeasureCellInput> inputs = measure_cell_inputs(window.measures);
    auto read = measure::read_staff_cells(meta, window, inputs);
    if (!read) {
        stage.error = read.error();
        return stage;
    }
    measure::StaffReadResult result = read.take();
    report_cell_failures(result.failures);
    stage.symbols = std::move(result.symbols);
    stage.rows = std::move(result.rows);
    stage.cell_ms = std::move(result.cell_ms);
    return stage;
}

} // namespace aiaomr::cli
