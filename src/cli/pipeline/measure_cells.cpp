#include "measure_cells.hpp"

#include <iostream>
#include <utility>
#include <vector>

namespace aiaomr::cli {

std::vector<measure::MeasureCellInput>
measure_cell_inputs(std::span<const skeleton::MeasureCrop> measures) {
    std::vector<measure::MeasureCellInput> inputs;
    inputs.reserve(measures.size());
    for (const skeleton::MeasureCrop& crop : measures) {
        inputs.push_back({crop.time_beats, crop.time_beat_type, crop.multi_rest_count});
    }
    return inputs;
}

void report_cell_failures(const std::vector<measure::CellFailure>& failures) {
    for (const measure::CellFailure& failure : failures) {
        std::cerr << "aiaomr: " << failure.stage << ": cell " << failure.index << ": "
                  << failure.code << ": " << failure.message << "\n";
    }
}

common::Result<measure::MeasureResult>
read_measure_stage_cells(const skeleton::ScoreMeta& meta, const skeleton::MeasureCropWindow& window,
                         const measure::MeasureCellsOptions& options,
                         std::span<const measure::StaffSymbols> staff_symbols) {
    // 投影先落到局部容器再传 span（避免临时容器跨调用生命周期的歧义）。
    const std::vector<measure::MeasureCellInput> inputs = measure_cell_inputs(window.measures);
    auto read = measure::read_measure_cells(meta, window, inputs, options, staff_symbols);
    if (!read) {
        return read.error();
    }
    measure::MeasureResult result = read.take();
    for (const measure::MeasureCell& cell : result.cells) {
        report_cell_failures(cell.failures);
    }
    return result;
}

} // namespace aiaomr::cli
