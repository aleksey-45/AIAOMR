#pragma once

// crop/content_box：用灰度投影找有效乐谱区域，去掉黑边/纯白边/装订阴影。
// 页面本身不裁切，只返回 content 矩形（由 skeleton 决定裁片）。

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// margin 为外扩比例（相对页面最长边）。
// 找不到显著内容（空白/单色/只有边框）返回 E_PURIFY_FAILED。
Result<common::Rect> find_content_box(const common::Image& image, double margin);

}  // namespace aiaomr::purify::detail
