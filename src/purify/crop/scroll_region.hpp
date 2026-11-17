#pragma once

// crop/scroll_region：S 流程用掩码的行/列占比找滚动内容区。
#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// 去掉固定页眉/页脚/滚动条；找不到时返回整图矩形。
common::Rect scroll_content_rect(const common::Image& image, const Mask& mask);

}  // namespace aiaomr::purify::detail
