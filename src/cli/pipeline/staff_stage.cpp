#include "staff_stage.hpp"

#include <chrono>
#include <cstdint>
#include <optional>

#include "aiaomr/common/api.hpp"
#include "cell_failure.hpp"
#include "parallel_cells.hpp"

namespace aiaomr::cli {

StaffStageResult read_staff_stage(const skeleton::SkeletonResult& skeleton) {
    StaffStageResult stage;
    const std::size_t count = skeleton.measures.size();
    // 格与格之间无共享可变状态（模板缓存已加锁），按格并行；结果按 crop 顺序回填，
    // 保证 staff.json/事件与串行路径逐字节一致。
    std::vector<measure::StaffSymbols> symbols(count);
    std::vector<double> cell_ms(count, 0.0);
    std::vector<uint8_t> timed(count, 0);
    std::vector<std::optional<common::Error>> errors(count);
    parallel_for_cells(count, [&](std::size_t index) {
        const skeleton::MeasureCrop& crop = skeleton.measures[index];
        measure::StaffSymbols item;
        item.index = crop.index;
        if (crop.multi_rest_count <= 1) {
            const auto started = std::chrono::steady_clock::now();
            auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
            cell_ms[index] = std::chrono::duration<double, std::milli>(
                                 std::chrono::steady_clock::now() - started)
                                 .count();
            timed[index] = true;
            if (read) {
                item = read.take();
            } else {
                errors[index] = read.error();
            }
        }
        symbols[index] = std::move(item);
    });
    // 跨小节弧需要相邻两格拼图；逐格并行结束后再补一次，只追加跨越边界的 tie/slur。
    measure::complete_cross_measure_connectors(skeleton.measures, symbols);
    // 失败诊断与逐格耗时按格序回填，stderr 顺序与串行路径一致。
    stage.symbols.reserve(count);
    stage.cell_ms.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        if (errors[index].has_value()) {
            report_cell_failure(&symbols[index].warnings, "staff_symbols_failed", "staff",
                                skeleton.measures[index].index, *errors[index]);
        }
        if (timed[index]) {
            stage.cell_ms.push_back(cell_ms[index]);
        }
        stage.symbols.push_back(std::move(symbols[index]));
    }
    return stage;
}

} // namespace aiaomr::cli
