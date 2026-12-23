#pragma once

// crop/content_box：用灰度投影找有效乐谱区域，去掉黑边/纯白边/装订阴影。
// 页面本身不裁切，只返回 content 矩形（由 skeleton 决定裁片）。

#include "aiaomr/common/api.hpp"
#include "../internal/image_ops.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// margin 为外扩比例（相对页面最长边）。
// precomputed_gray 非空时必须是同一 image 的 to_gray 结果（调用方保证尺寸/像素一致），
// 用于 P 路径复用去斜阶段的整页灰度，省一次整页 to_gray。
// 找不到显著内容（空白/单色/只有边框）返回 E_PURIFY_FAILED。
Result<common::Rect> find_content_box(const common::Image& image, double margin,
                                      const GrayImage* precomputed_gray = nullptr);

}  // namespace aiaomr::purify::detail
