#pragma once

// P 类流程：单页/多页净化。
#include <span>

#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

Result<PurifiedSet> purify_pages(std::span<const common::Image> frames,
                                 const PurifyOptions& options);

}  // namespace aiaomr::purify::detail
