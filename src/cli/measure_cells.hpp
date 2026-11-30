#pragma once

// CLI 内部：单格的 TAB/休止/审计读取。格子之间没有共享可变状态，可安全并行；
// 结果按 index 回填，保证 measure.json 与串行路径逐字节一致。
#include <optional>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {

struct MeasureCellOutcome {
    measure::MeasureCell cell;
    double read_ms{0.0};
    double rests_ms{0.0};
    double audit_ms{0.0};
    bool read_attempted{false};
    std::optional<common::Error> measure_error;
    std::optional<common::Error> rests_error;
    std::optional<common::Error> audit_error;
};

// 读一格：TAB → 休止 → 残差审计。失败写进 outcome 的 error 字段，不打印；
// 诊断由调用方按格序输出，避免并行时 stderr 交错。run_audit=false 时跳过残差审计
// （audit 只进 dump/review，产品路径不需要）。
MeasureCellOutcome read_measure_cell(const skeleton::MeasureCrop& crop, int string_count,
                                     bool video_scale, const measure::ReadOptions& read_options,
                                     const measure::RestOptions& rest_options,
                                     const measure::AuditOptions& audit_options, bool run_audit,
                                     const measure::StaffSymbols* staff_symbols);

} // namespace aiaomr::cli
