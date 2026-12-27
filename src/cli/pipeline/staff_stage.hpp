#pragma once

#include <optional>
#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {

// 逐显示格读符头/符干（窗口）：meta 为 append_window 后前缀完整的 ScoreMeta，window 为本
// 窗口几何数据 + 仅窗口有效的像素。多小节格给空结果，错误降级为 warning，不阻断整曲。
struct StaffStageResult {
    std::vector<measure::StaffSymbols> symbols;
    // read_staff_cells 的逐 kept staff 行（含非目标轨）：staff review 画全部行要用。
    std::vector<measure::StaffRowSymbols> rows;
    std::vector<double> cell_ms;        // 每格读图耗时（ms）；跳过的多小节格不记录
    std::optional<common::Error> error; // 仅阶段级错误（输入投影长度不匹配），不阻断口径
};

StaffStageResult read_staff_stage(const skeleton::ScoreMeta& meta,
                                  const skeleton::MeasureCropWindow& window);

// staff 汇总：staff.done 的计数与 timings 聚合；窗口累加后整曲一次发出。
struct StaffAggregate {
    int noteheads{0};
    int stems{0};
    int beams{0};
    int flags{0};
    measure::StaffSymbolTimings timings;
    measure::StaffSymbolCounts counts;
};

StaffAggregate aggregate_staff(const std::vector<measure::StaffSymbols>& symbols);

// 多 staff 行系统（如钢琴双谱表）：review 需按行取 T17 StaffRowSymbols 才能画全部行；单行/legacy
// 仍走既有目标符号路径。窗口按页切，单行/多行混排单元见交付报告（34 单元均整曲同构）。
bool has_multiple_staff_rows(std::span<const skeleton::MeasureCrop> measures);

} // namespace aiaomr::cli
