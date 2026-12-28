#pragma once

// purify/system/strip：把页内系统切成独立系统条（迁移期 additive；不改页像素/检测）。

#include <span>
#include <vector>

#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

std::vector<PurifiedSystem> build_system_records(const PurifiedPage& page);
void rebuild_system_records(PurifiedSet& set);
void append_system_records(PurifiedSet& set, const PurifiedPage& page);

// 展示投影的实现（public compose_pages 的 detail 入口，避免 api.cpp 持有重建逻辑）。
Result<std::vector<PurifiedPage>> compose_pages_from_systems(const PurifiedSet& set,
                                                             std::span<const int> page_indices,
                                                             bool with_mask);

}  // namespace aiaomr::purify::detail
