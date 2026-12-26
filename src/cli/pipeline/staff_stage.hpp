#pragma once

#include <optional>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {

// 逐显示格读符头/符干；多小节格给空结果，错误降级为 warning，不阻断整曲。
struct StaffStageResult {
    std::vector<measure::StaffSymbols> symbols;
    // read_staff_cells 的逐 kept staff 行（含非目标轨）：staff review 画全部行要用。
    std::vector<measure::StaffRowSymbols> rows;
    std::vector<double> cell_ms;        // 每格读图耗时（ms）；跳过的多小节格不记录
    std::optional<common::Error> error; // 仅阶段级错误（输入投影长度不匹配），不阻断口径
};

StaffStageResult read_staff_stage(const skeleton::SkeletonResult& skeleton);

} // namespace aiaomr::cli
