#pragma once

// purify/system/strip：把页内系统切成独立系统条（迁移期 additive；不改页像素/检测）。

#include <vector>

#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

std::vector<PurifiedSystem> build_system_records(const PurifiedPage& page);
void rebuild_system_records(PurifiedSet& set);
void append_system_records(PurifiedSet& set, const PurifiedPage& page);

}  // namespace aiaomr::purify::detail
