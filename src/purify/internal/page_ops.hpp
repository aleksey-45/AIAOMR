#pragma once

// purify 层内部页面级算子：矩形缩放与 options 夹取（不属于 public API）。

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

// 矩形按比例缩放并夹到页内；空结果返回空矩形。
common::Rect scale_rect(const common::Rect& rect, double scale_x, double scale_y, int max_width,
                        int max_height);

// options 字段统一夹到合理区间（坏配置不让流程崩）。
int effective_max_side(int max_side_px);
int effective_max_pages(int max_pages);
double effective_min_overlap(double min_overlap);
double effective_content_margin(double content_margin);

}  // namespace aiaomr::purify::detail
