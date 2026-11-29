#pragma once

// V 类流程：帧序/去重/拼接。
#include <span>

#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"

namespace aiaomr::purify::detail {

Result<PurifiedSet> purify_video(std::span<const common::Image> frames,
                                 const recognition::ImageProfile& profile,
                                 const PurifyOptions& options);

}  // namespace aiaomr::purify::detail
