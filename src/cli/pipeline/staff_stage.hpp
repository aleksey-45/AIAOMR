#pragma once

#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli {

// 逐显示格读符头/符干；多小节格给空结果，错误降级为 warning，不阻断整曲。
struct StaffStageResult {
    std::vector<measure::StaffSymbols> symbols;
    std::vector<double> cell_ms;   // 每格读图耗时（ms）；跳过的多小节格不记录
};

StaffStageResult read_staff_stage(const skeleton::SkeletonResult& skeleton);

}  // namespace aiaomr::cli
