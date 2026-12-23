#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "parallel_cells.hpp"

// A2/A12-2 阶段编排（从 CLI 下沉）：多小节休止、无 TAB、audit 调度、逐格失败占位与相邻对
// 跨小节弧；入参 skeleton 只在本文件投影为 MeasureInput/MeasureNeighbor（skeleton 投影
// 入口），四个 reader 与 complete_cross_measure_connectors 只收值类型投影；逐格并行按 index
// 回填，判定与输出不变。

namespace aiaomr::measure {
namespace {

double elapsed_ms(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
}

std::string error_code_text(const common::Error& error) {
    return std::string(common::error_code_name(error.code));
}

MeasureCellInput input_at(std::span<const MeasureCellInput> inputs, std::size_t index) {
    return index < inputs.size() ? inputs[index] : MeasureCellInput{};
}

} // namespace

Result<StaffReadResult> read_staff_cells(const skeleton::SkeletonResult& skeleton,
                                         std::span<const MeasureCellInput> inputs,
                                         const StaffSymbolOptions& options) {
    const std::size_t count = skeleton.measures.size();
    if (!inputs.empty() && inputs.size() != count) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "read_staff_cells: inputs size " + std::to_string(inputs.size()) +
                                      " != measures size " + std::to_string(count));
    }
    std::vector<skeleton::MeasureInput> crops;
    std::vector<skeleton::MeasureNeighbor> neighbors;
    crops.reserve(count);
    neighbors.reserve(count > 1 ? count - 1 : 0);
    for (std::size_t index = 0; index < count; ++index) {
        crops.push_back(skeleton::measure_crop_input(skeleton.measures[index]));
        if (index + 1 < count) {
            neighbors.push_back(
                skeleton::measure_neighbor(skeleton.measures[index], skeleton.measures[index + 1]));
        }
    }
    StaffReadResult stage;
    stage.symbols.resize(count);
    std::vector<std::optional<common::Error>> errors(count);
    std::vector<double> cell_ms(count, 0.0);
    std::vector<uint8_t> timed(count, 0);
    detail::parallel_for_cells(count, [&](std::size_t index) {
        const skeleton::MeasureInput& crop = crops[index];
        const MeasureCellInput cell_input = input_at(inputs, index);
        StaffSymbols item;
        item.index = crop.index;
        // 多小节休止格按契约不读 staff；失败与耗时口径沿旧 CLI staff_stage。
        if (cell_input.multi_rest_count <= 1) {
            const auto started = std::chrono::steady_clock::now();
            auto read = read_staff_symbols(crop, options);
            cell_ms[index] = elapsed_ms(started);
            timed[index] = 1;
            if (read) {
                item = read.take();
            } else {
                errors[index] = read.error();
            }
        }
        stage.symbols[index] = std::move(item);
    });
    // 相邻对显式传入：neighbors 与 crops/symbols 同序，仅补 (i, i+1)。
    complete_cross_measure_connectors(crops, neighbors, stage.symbols);
    stage.cell_ms.reserve(count);
    stage.failures.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        if (timed[index] != 0) {
            stage.cell_ms.push_back(cell_ms[index]);
        }
        if (!errors[index].has_value()) {
            continue;
        }
        const common::Error& error = *errors[index];
        stage.symbols[index].warnings.push_back(
            {"staff_symbols_failed", error.message, std::nullopt});
        stage.failures.push_back(
            {stage.symbols[index].index, "staff", error_code_text(error), error.message});
    }
    return stage;
}

Result<MeasureResult> read_measure_cells(const skeleton::SkeletonResult& skeleton,
                                         std::span<const MeasureCellInput> inputs,
                                         const MeasureCellsOptions& options,
                                         std::span<const StaffSymbols> staff_symbols) {
    const std::size_t count = skeleton.measures.size();
    if (!inputs.empty() && inputs.size() != count) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "read_measure_cells: inputs size " +
                                      std::to_string(inputs.size()) + " != measures size " +
                                      std::to_string(count));
    }
    MeasureResult result;
    result.cells.resize(count);
    std::map<int, const StaffSymbols*> staff_by_index;
    for (const StaffSymbols& item : staff_symbols) {
        staff_by_index[item.index] = &item;
    }
    const int string_count = skeleton.meta.string_count;
    detail::parallel_for_cells(count, [&](std::size_t index) {
        const skeleton::MeasureInput crop = skeleton::measure_crop_input(skeleton.measures[index]);
        const MeasureCellInput cell_input = input_at(inputs, index);
        const auto symbols_it = staff_by_index.find(crop.index);
        const StaffSymbols* symbols =
            symbols_it == staff_by_index.end() ? nullptr : symbols_it->second;
        MeasureCell& cell = result.cells[index];
        MeasureData data;
        if (cell_input.multi_rest_count > 1) {
            // 输入契约禁读多小节字段：TAB-only 阶段只给空 columns（不标 abstain、不复制裁片）。
            data.index = crop.index;
        } else if (string_count <= 0 || crop.tab_lines.empty()) {
            // 没有 TAB 行的谱面（如 staff+staff）：TAB 读数不在本谱范围内，跳过而不是弃权。
            data.index = crop.index;
            data.warnings.push_back(
                {"tab_row_missing", "no TAB row in measure crop", std::nullopt});
        } else {
            MeasureContext measure_context;
            measure_context.strings = string_count;
            measure_context.time_beats = cell_input.time_beats;
            measure_context.time_beat_type = cell_input.time_beat_type;
            const auto started = std::chrono::steady_clock::now();
            auto measure_data = read_measure(crop, measure_context, options.read);
            cell.read_ms = elapsed_ms(started);
            cell.read_attempted = true;
            if (!measure_data) {
                const common::Error& error = measure_data.error();
                if (options.run_audit) {
                    cell.audit_state = CellAuditState::kSkippedCellFailure;
                }
                cell.failures.push_back(
                    {crop.index, "measure", error_code_text(error), error.message});
                return;
            }
            data = measure_data.take();
        }
        const int cell_index = data.index;
        cell.measure = std::move(data);
        RestData rest_data;
        rest_data.index = cell_index;
        if (cell_input.multi_rest_count <= 1) {
            const auto started = std::chrono::steady_clock::now();
            auto rests = read_rests(crop, *cell.measure, options.rests, symbols);
            cell.rests_ms = elapsed_ms(started);
            if (rests) {
                rest_data = rests.take();
            } else {
                const common::Error& error = rests.error();
                rest_data.warnings.push_back({"rest_failed", error.message, std::nullopt});
                cell.failures.push_back(
                    {cell_index, "rests", error_code_text(error), error.message});
            }
        }
        cell.rests = std::move(rest_data);
        // 逐格残差审计：多小节休止格按契约不读 staff/TAB，直接记 skipped（不当漏检）；
        // 产品路径（无 dump/review）默认不跑 audit，保持 audit 为空，避免把“没跑”误报成 0 候选。
        CoverageAudit audit;
        audit.index = crop.index;
        if (cell_input.multi_rest_count > 1) {
            audit.warnings.push_back({"audit_skipped_multi_rest",
                                      "multi-rest cell: staff/TAB not read by contract",
                                      std::nullopt});
            cell.audit_state = CellAuditState::kSkippedMultiRest;
        } else if (options.run_audit) {
            static const StaffSymbols kEmptySymbols;
            const auto started = std::chrono::steady_clock::now();
            auto audit_result =
                audit_measure(crop, *cell.measure, *cell.rests,
                              symbols != nullptr ? *symbols : kEmptySymbols, options.audit);
            cell.audit_ms = elapsed_ms(started);
            if (audit_result) {
                audit = audit_result.take();
                cell.audit_state = CellAuditState::kExecuted;
            } else {
                const common::Error& error = audit_result.error();
                audit.warnings.push_back({"audit_failed", error.message, std::nullopt});
                cell.failures.push_back(
                    {cell_index, "audit", error_code_text(error), error.message});
                cell.audit_state = CellAuditState::kFailed;
            }
        } else {
            cell.audit_state = CellAuditState::kNotRequested;
        }
        if (cell_input.multi_rest_count > 1 || options.run_audit) {
            cell.audit = std::move(audit);
        }
    });
    return result;
}

} // namespace aiaomr::measure
