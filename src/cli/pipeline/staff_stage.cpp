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

StaffAggregate aggregate_staff(const std::vector<measure::StaffSymbols>& symbols) {
    StaffAggregate aggregate;
    for (const measure::StaffSymbols& item : symbols) {
        aggregate.noteheads += static_cast<int>(item.noteheads.size());
        aggregate.stems += static_cast<int>(item.stems.size());
        aggregate.beams += static_cast<int>(item.beams.size());
        aggregate.flags += static_cast<int>(item.flags.size());
        aggregate.timings += item.timings;
        aggregate.counts.thresholded += item.counts.thresholded;
        aggregate.counts.local_max += item.counts.local_max;
        aggregate.counts.verified += item.counts.verified;
        aggregate.counts.hollow_checked += item.counts.hollow_checked;
    }
    return aggregate;
}

bool has_multiple_staff_rows(std::span<const skeleton::MeasureCrop> measures) {
    for (const skeleton::MeasureCrop& crop : measures) {
        int count = 0;
        for (const skeleton::MeasureRow& row : crop.rows) {
            if (row.kind == skeleton::RowKind::kStaff && row.lines.size() >= 2) {
                ++count;
            }
        }
        if (count > 1) {
            return true;
        }
    }
    return false;
}

} // namespace aiaomr::cli
