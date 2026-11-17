#pragma once

// mask/overlay：掩码的基础操作（填充/裁剪/缩放/合并/连通域）。
// 约定：0=可用，255=无证据；只标记，不改像素。

#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

Mask make_mask(int width, int height);
void fill_mask_rect(Mask& mask, const common::Rect& rect, uint8_t value);
Mask crop_mask(const Mask& mask, const common::Rect& rect);
Mask resize_mask(const Mask& mask, int width, int height);   // 最近邻
double mask_coverage(const Mask& mask);
common::Rect mask_bbox(const Mask& mask);
// 连通域外接框（面积 >= min_area_px），按 (y, x) 稳定排序。
std::vector<common::Rect> mask_regions(const Mask& mask, int min_area_px);

}  // namespace aiaomr::purify::detail
