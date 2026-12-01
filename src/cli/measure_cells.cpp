#include "measure_cells.hpp"

#include <chrono>
#include <utility>

namespace aiaomr::cli {
namespace {

double elapsed_ms(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
}

} // namespace

MeasureCellOutcome read_measure_cell(const skeleton::MeasureCrop& crop, int string_count,
                                     bool video_scale, const measure::ReadOptions& read_options,
                                     const measure::RestOptions& rest_options,
                                     const measure::AuditOptions& audit_options, bool run_audit,
                                     const measure::StaffSymbols* staff_symbols) {
    MeasureCellOutcome outcome;
    measure::MeasureCell& cell = outcome.cell;
    measure::MeasureData data;
    if (crop.multi_rest_count > 1) {
        // 输入契约禁读多小节字段：TAB-only 阶段只给空 columns（不标 abstain、不复制裁片）。
        data.index = crop.index;
    } else if (string_count <= 0) {
        // 没有 TAB 行的谱面（如 staff+staff）：TAB 读数不在本谱范围内，跳过而不是弃权。
        data.index = crop.index;
        data.warnings.push_back({"tab_row_missing", "no TAB row in measure crop", std::nullopt});
    } else {
        measure::MeasureContext measure_context;
        measure_context.strings = string_count;
        measure_context.video_scale = video_scale;
        measure_context.time_beats = crop.time_beats;
        measure_context.time_beat_type = crop.time_beat_type;
        const auto started = std::chrono::steady_clock::now();
        auto measure_data = measure::read_measure(crop, measure_context, read_options);
        outcome.read_ms = elapsed_ms(started);
        outcome.read_attempted = true;
        if (!measure_data) {
            outcome.measure_error = measure_data.error();
            return outcome;
        }
        data = measure_data.take();
    }
    const int cell_index = data.index;
    cell.measure = std::move(data);
    measure::RestData rest_data;
    rest_data.index = cell_index;
    if (crop.multi_rest_count <= 1) {
        const auto started = std::chrono::steady_clock::now();
        auto rests = measure::read_rests(crop, *cell.measure, rest_options, staff_symbols);
        outcome.rests_ms = elapsed_ms(started);
        if (rests) {
            rest_data = rests.take();
        } else {
            outcome.rests_error = rests.error();
        }
    }
    cell.rests = std::move(rest_data);
    // 逐格残差审计：多小节休止格按契约不读 staff/TAB，直接记 skipped（cell1 这类不当漏检）；
    // 产品路径（无 dump/review）默认不跑 audit，保持 audit 为空，避免把“没跑”误报成 0 候选。
    measure::CoverageAudit audit;
    audit.index = crop.index;
    if (crop.multi_rest_count > 1) {
        audit.warnings.push_back({"audit_skipped_multi_rest",
                                  "multi-rest cell: staff/TAB not read by contract", std::nullopt});
    } else if (run_audit) {
        static const measure::StaffSymbols kEmptySymbols;
        const auto started = std::chrono::steady_clock::now();
        auto audit_result = measure::audit_measure(
            crop, *cell.measure, *cell.rests,
            staff_symbols != nullptr ? *staff_symbols : kEmptySymbols, audit_options);
        outcome.audit_ms = elapsed_ms(started);
        if (audit_result) {
            audit = audit_result.take();
        } else {
            outcome.audit_error = audit_result.error();
        }
    }
    if (crop.multi_rest_count > 1 || run_audit) {
        cell.audit = std::move(audit);
    }
    return outcome;
}

} // namespace aiaomr::cli
