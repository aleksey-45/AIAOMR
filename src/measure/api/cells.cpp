#include "aiaomr/measure/api.hpp"
#include "aiaomr/measure/training_export.hpp"

#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../internal/row_frame.hpp"
#include "../internal/image.hpp"
#include "../audit/internal.hpp"
#include "../staff/rest_internal.hpp"
#include "../staff/symbols/internal.hpp"
#include "parallel_cells.hpp"

// A2/A12-2/T16 阶段编排（从 CLI 下沉）：多小节休止、无 TAB、audit 调度、逐格失败占位与相邻对
// 跨小节弧；入参 skeleton 只在本文件投影为 MeasureInput/MeasureNeighbor；逐格并行按 index
// 回填。T16：多 staff 行不合并；symbols=目标行（legacy 语义），rows=全部 kept staff 行
// （row-local 帧），非目标行失败只进 row_failures 不阻断目标；只给目标行补跨小节弧。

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

// measure 读取专用投影：只复制 read_measure/read_rests/audit 实际消费的字段与图。
// 与 skeleton::measure_crop_input 的区别：不拷 staff_image（measure 读取不用它）；多行只拷
// 目标行行图（read_rests 目标链只读目标行；其它行由 read_measure_rows 负责）。像素内容与
// 原投影逐字节相同，只是不再搬运无用副本。
skeleton::MeasureInput measure_read_input(const skeleton::MeasureCrop& source,
                                          const skeleton::MeasureCropImages& images) {
    skeleton::MeasureInput input;
    input.index = source.index;
    input.image = images.image;
    input.tab_image = images.tab_image;
    input.slide_margin_left = images.slide_margin_left;
    input.slide_margin_right = images.slide_margin_right;
    input.staff_local_box = source.staff_local_box;
    input.tab_local_box = source.tab_local_box;
    input.deg = source.deg;
    input.staff_lines = source.staff_lines;
    input.tab_lines = source.tab_lines;
    input.rows = source.rows;
    input.glyph_exclusions = source.glyph_exclusions;
    if (!source.rows.empty()) {
        const auto target = detail::target_staff_row_index(source.rows);
        input.row_images.resize(source.rows.size());
        if (target && target.value() >= 0 &&
            static_cast<std::size_t>(target.value()) < images.rows.size() &&
            !images.rows[static_cast<std::size_t>(target.value())].empty()) {
            input.row_images[static_cast<std::size_t>(target.value())] =
                images.rows[static_cast<std::size_t>(target.value())];
        }
    }
    return input;
}

// 行读取前的空占位（多小节休止不读图，但保留每行身份；目标行符号稍后同步 stage.symbols）。
void append_row_placeholders(const skeleton::MeasureInput& crop, const skeleton::ScoreMeta& meta,
                             std::vector<StaffRowSymbols>& rows, int* target_pos) {
    if (crop.rows.empty()) {
        rows.push_back(detail::legacy_row_meta(meta, crop.index));
        *target_pos = 0;
        return;
    }
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (!detail::is_symbol_staff_row(row)) {
            continue;
        }
        if (row.target) {
            *target_pos = static_cast<int>(rows.size());
        }
        rows.push_back(detail::row_meta(row, crop.index));
    }
}

} // namespace

Result<StaffReadResult> read_staff_cells(const skeleton::ScoreMeta& meta,
                                         const skeleton::MeasureCropWindow& window,
                                         std::span<const MeasureCellInput> inputs,
                                         const StaffSymbolOptions& options) {
    const std::size_t count = window.measures.size();
    if (!inputs.empty() && inputs.size() != count) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "read_staff_cells: inputs size " + std::to_string(inputs.size()) +
                                      " != measures size " + std::to_string(count));
    }
    if (const auto invalid = detail::validate_target_rows(meta, window)) {
        return *invalid;
    }
    // 相邻对几何只读 box/page/system（轻量）；整份 MeasureInput 不常驻：逐格在 worker 内
    // 建 staff 轻量投影、用完即弃，相邻对补检按对现建帧引用（见下）。
    std::vector<skeleton::MeasureNeighbor> neighbors;
    neighbors.reserve(count > 1 ? count - 1 : 0);
    for (std::size_t index = 0; index + 1 < count; ++index) {
        neighbors.push_back(
            skeleton::measure_neighbor(window.measures[index], window.measures[index + 1]));
    }
    StaffReadResult stage;
    stage.symbols.resize(count);
    std::vector<std::optional<common::Error>> errors(count);
    std::vector<std::vector<StaffRowSymbols>> rows_by_cell(count);
    std::vector<std::vector<CellFailure>> row_failures_by_cell(count);
    std::vector<int> target_row_pos(count, -1);
    std::vector<double> cell_ms(count, 0.0);
    std::vector<uint8_t> timed(count, 0);
    detail::parallel_for_cells(count, [&](std::size_t index) {
        const skeleton::MeasureInput crop =
            detail::staff_crop_input(window.measures[index], window.images[index]);
        const MeasureCellInput cell_input = input_at(inputs, index);
        StaffSymbols item;
        item.index = crop.index;
        std::vector<StaffRowSymbols>& rows = rows_by_cell[index];
        // 多小节休止格按契约不读 staff；保留行占位，目标行符号与 stage.symbols 同步。
        if (cell_input.multi_rest_count > 1) {
            append_row_placeholders(crop, meta, rows, &target_row_pos[index]);
            stage.symbols[index] = std::move(item);
            return;
        }
        const auto started = std::chrono::steady_clock::now();
        if (crop.rows.empty()) {
            // legacy 单 staff+TAB：旧路径零变更；行容器由 ScoreMeta 合成目标行。
            auto read = detail::staff::read_staff_symbols_single(crop, options);
            StaffRowSymbols entry = detail::legacy_row_meta(meta, crop.index);
            if (read) {
                item = read.take();
            } else {
                errors[index] = read.error();
            }
            rows.push_back(std::move(entry));
            target_row_pos[index] = 0;
        } else {
            for (std::size_t row_index = 0; row_index < crop.rows.size(); ++row_index) {
                const skeleton::MeasureRow& row = crop.rows[row_index];
                if (!detail::is_symbol_staff_row(row)) {
                    continue;
                }
                StaffRowSymbols entry = detail::row_meta(row, crop.index);
                auto read = detail::staff::read_staff_symbol_row(crop, row, row_index, options);
                if (read) {
                    if (row.target) {
                        item = read.take();
                        target_row_pos[index] = static_cast<int>(rows.size());
                    } else {
                        entry.symbols = read.take();
                    }
                    rows.push_back(std::move(entry));
                    continue;
                }
                const common::Error& error = read.error();
                const std::string message =
                    "row " + std::to_string(row.row_index) + ": " + error.message;
                if (row.target) {
                    errors[index] = error;
                    target_row_pos[index] = static_cast<int>(rows.size());
                    rows.push_back(std::move(entry));
                } else {
                    // 其它轨失败不阻断目标主链；留空符号 + warning + row_failures（T17 处理）。
                    entry.symbols.index = crop.index;
                    entry.symbols.warnings.push_back({"staff_row_failed", message, std::nullopt});
                    row_failures_by_cell[index].push_back(
                        {crop.index, "staff_row", error_code_text(error), message});
                    rows.push_back(std::move(entry));
                }
            }
        }
        cell_ms[index] = elapsed_ms(started);
        timed[index] = 1;
        stage.symbols[index] = std::move(item);
    });
    // 相邻对显式传入：仅补目标行（旧契约）；其它行跨小节弧属 T17。每对只在 worker 内保留
    // 左右两格 staff 帧（窗口图/局部框 scratch 引用，不深拷）；各对只读左右格非-connectors
    // 字段与右格既有 connectors、只写右格 connectors（左格 connectors 不参与），故按对并行
    // 调用与整体调用等价。
    if (count >= 2) {
        const std::span<StaffSymbols> symbols(stage.symbols);
        detail::parallel_for_cells(count - 1, [&](std::size_t pair) {
            common::Image scratches[2];
            detail::FrameCrop left =
                detail::cross_frame_input(window.measures[pair], window.images[pair], scratches[0]);
            detail::FrameCrop right = detail::cross_frame_input(
                window.measures[pair + 1], window.images[pair + 1], scratches[1]);
            const skeleton::MeasureInput pair_crops[2] = {left.crop, right.crop};
            const common::Image* pair_frames[2] = {left.image, right.image};
            detail::complete_cross_measure_connectors_frames(
                std::span<const skeleton::MeasureInput>(pair_crops),
                std::span<const common::Image* const>(pair_frames, 2),
                std::span<const skeleton::MeasureNeighbor>(neighbors).subspan(pair, 1),
                symbols.subspan(pair, 2));
        });
    }
    stage.cell_ms.reserve(count);
    stage.failures.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        if (timed[index] != 0) {
            stage.cell_ms.push_back(cell_ms[index]);
        }
        if (errors[index].has_value()) {
            const common::Error& error = *errors[index];
            stage.symbols[index].warnings.push_back(
                {"staff_symbols_failed", error.message, std::nullopt});
            stage.failures.push_back(
                {stage.symbols[index].index, "staff", error_code_text(error), error.message});
        }
        for (const CellFailure& failure : row_failures_by_cell[index]) {
            stage.row_failures.push_back(failure);
        }
        // 目标行容器条目镜像最终目标符号（含跨小节弧/warning）。
        if (target_row_pos[index] >= 0) {
            rows_by_cell[index][static_cast<std::size_t>(target_row_pos[index])].symbols =
                stage.symbols[index];
        }
        for (StaffRowSymbols& entry : rows_by_cell[index]) {
            stage.rows.push_back(std::move(entry));
        }
    }
    return stage;
}

Result<MeasureResult> read_measure_cells(const skeleton::ScoreMeta& meta,
                                         const skeleton::MeasureCropWindow& window,
                                         std::span<const MeasureCellInput> inputs,
                                         const MeasureCellsOptions& options,
                                         std::span<const StaffSymbols> staff_symbols) {
    const std::size_t count = window.measures.size();
    if (!inputs.empty() && inputs.size() != count) {
        return common::make_error(common::ErrorCode::kMeasureFailed,
                                  "read_measure_cells: inputs size " +
                                      std::to_string(inputs.size()) + " != measures size " +
                                      std::to_string(count));
    }
    if (const auto invalid = detail::validate_target_rows(meta, window)) {
        return *invalid;
    }
    MeasureResult result;
    result.cells.resize(count);
    std::map<int, const StaffSymbols*> staff_by_index;
    for (const StaffSymbols& item : staff_symbols) {
        staff_by_index[item.index] = &item;
    }
    const int string_count = meta.string_count;
    std::vector<common::Error> export_errors(count);
    detail::parallel_for_cells(count, [&](std::size_t index) {
        const skeleton::MeasureInput crop =
            measure_read_input(window.measures[index], window.images[index]);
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
            // tab_row_missing 只在“参数/行计划期望 TAB”时才是缺行告警：行计划含 TAB 行，
            // 或 legacy rows 空但 string_count>0（bass/guitar）。staff-only 单元（如
            // piano:staff,staff*，string_count=0 且无 TAB 行）本就不该读 TAB，不告警。
            const bool tab_expected =
                string_count > 0 ||
                std::any_of(crop.rows.begin(), crop.rows.end(),
                            [](const auto& row) { return row.kind == skeleton::RowKind::kTab; });
            if (tab_expected) {
                data.warnings.push_back(
                    {"tab_row_missing", "no TAB row in measure crop", std::nullopt});
            }
        } else {
            MeasureContext measure_context;
            measure_context.strings = string_count;
            measure_context.time_beats = cell_input.time_beats;
            measure_context.time_beat_type = cell_input.time_beat_type;
            if (!options.training_dump_dir.empty()) {
                auto exported = export_training_tab_candidates(
                    crop, measure_context, options.read, crop.index, options.training_dump_dir);
                if (!exported) {
                    export_errors[index] = exported.error();
                }
            }
            const auto started = std::chrono::steady_clock::now();
            auto measure_data = [&]() {
                return read_measure(crop, measure_context, options.read);
            }();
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
        detail::InkMasks shared_ink;
        const bool share_rest_ink =
            crop.rows.empty() && cell_input.multi_rest_count <= 1 && !crop.image.empty();
        if (cell_input.multi_rest_count <= 1) {
            const auto started = std::chrono::steady_clock::now();
            auto rests = [&]() {
                if (share_rest_ink) {
                    // legacy 单行：rest 与 audit 都读 crop.image 的同一张 InkMasks —— 只算一次
                    // （to_gray+Otsu+hysteresis），rest 模板路径保留 ink_rich 给 audit。
                    shared_ink = detail::make_ink_masks(detail::to_gray(crop.image));
                    return detail::rest::read_rests_with_ink(
                        crop, *cell.measure, options.rests, symbols, shared_ink,
                        options.run_audit && symbols != nullptr);
                }
                return read_rests(crop, *cell.measure, options.rests, symbols);
            }();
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
        } else if (options.run_audit && symbols == nullptr) {
            // D1：调用方没给该格 staff 符号时不能用空符号跑 audit（会把整格 staff 墨迹算成
            // residual 并标 kExecuted）；显式跳过并记 warning。
            audit.warnings.push_back({"audit_inputs_missing",
                                      "staff symbols not provided for this cell: audit skipped",
                                      std::nullopt});
            cell.audit_state = CellAuditState::kSkippedMissingInputs;
        } else if (options.run_audit) {
            const auto started = std::chrono::steady_clock::now();
            auto audit_result = [&]() {
                if (share_rest_ink) {
                    return detail::audit_measure_with_ink(crop, *cell.measure, *cell.rests,
                                                          *symbols, options.audit,
                                                          shared_ink.ink_rich);
                }
                return audit_measure(crop, *cell.measure, *cell.rests, *symbols, options.audit);
            }();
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
    for (const common::Error& error : export_errors) {
        if (error.code != common::ErrorCode::kNone) {
            return error;
        }
    }
    return result;
}

} // namespace aiaomr::measure
