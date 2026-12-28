#pragma once

// S 类流程：滚动长图切段/拼接。
#include <span>

#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

Result<PurifiedSet> purify_scroll(std::span<const common::Image> frames,
                                  const PurifyOptions& options, const common::RowPlan& plan);

}  // namespace aiaomr::purify::detail
