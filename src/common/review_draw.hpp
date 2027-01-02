#pragma once

// review 绘制（common 内部）：只给 write_review 使用，不进入 public API。
#include <string_view>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"

namespace aiaomr::common::detail {

// 按页面原生像素绘制 items/legend/footer，返回 BGR canvas（与 encode 的输入一致）；
// draw_ms 非空时写本次绘制墙钟毫秒（只含画布绘制，不含 PNG 编码/落盘）。
cv::Mat render_review_page(const ReviewPage& page, double* draw_ms = nullptr);

// 同 render_review_page，但 3 通道页图原地 RGB→BGR 并直接画在页图缓冲上（不再新建画布）；
// 1 通道仍走 GRAY2BGR 新画布。只给消费式写盘（write_review_moving）使用。
cv::Mat render_review_page_in_place(ReviewPage& page, double* draw_ms = nullptr);

// item.kind 是否已知：渲染分派与 annotations 校验共用同一张表，未知 kind 由 write_review 报错。
bool review_item_kind_known(std::string_view kind);

}  // namespace aiaomr::common::detail
