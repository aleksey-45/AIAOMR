#pragma once

// review 绘制（common 内部）：只给 write_review 使用，不进入 public API。
#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"

namespace aiaomr::common::detail {

// 按 scale 缩放并绘制 items/legend/footer，返回 BGR canvas（与 encode 的输入一致）。
cv::Mat render_review_page(const ReviewPage& page, double scale);

// 渲染耗时累计（review.render 计时事件用；只读）。
double review_render_total_ms();
long long review_render_calls();

}  // namespace aiaomr::common::detail
