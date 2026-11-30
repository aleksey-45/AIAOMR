#pragma once

// review 绘制内部头：只给 src/common/review/*.cpp 与 review_draw.cpp 共享画布/图元
// helper，不进入 public API，也不跨层暴露。绘图行为（颜色/线宽/坐标/顺序）由这些
// helper 的唯一实现保证，review PNG 不因 TU 划分变化。
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"

namespace aiaomr::common::detail {

// 颜色/文字尺度：review 项颜色种类很少，同一页所有 item 共用一个尺度。
cv::Scalar parse_hex_color(std::string_view hex);
double font_scale_for(const cv::Mat& canvas);
int line_width_for(const cv::Mat& canvas);

// 画布图元：填充类先 clone ROI 再 addWeighted，保留与原实现一致的半透明叠色。
void draw_filled_rect(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color, double alpha);
void draw_filled_poly(cv::Mat& canvas, const std::vector<cv::Point>& points,
                      const cv::Scalar& color, double alpha);
void draw_filled_ellipse(cv::Mat& canvas, cv::Point center, cv::Size axes, double angle,
                         const cv::Scalar& color, double alpha);
void draw_text_box(cv::Mat& canvas, int x, int y, const std::string& text, const cv::Scalar& color);
void draw_dashed_line(cv::Mat& canvas, cv::Point from, cv::Point to, const cv::Scalar& color,
                      int thickness, int dash = 12);

// 墨迹染色：只改暗像素/中心线附近的实际墨迹，不把谱线等背景一起染色。
void tint_points(cv::Mat& canvas, const std::vector<cv::Point>& points, const cv::Scalar& color,
                 double alpha);
void tint_ink_near_polyline(cv::Mat& canvas, const cv::Rect& rect,
                            const std::vector<cv::Point>& points, int radius,
                            const cv::Scalar& color, double alpha);
void tint_dark_pixels(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color);
void tint_glyph_ink(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color);

// 按 item.kind 分派绘制；调用顺序由 render_review_page 保证（items → legend → footer）。
void draw_item(cv::Mat& canvas, const ReviewItem& item);
void draw_legend(cv::Mat& canvas, const std::vector<ReviewItem>& items);
void draw_footer(cv::Mat& canvas, const std::string& footer);

} // namespace aiaomr::common::detail
