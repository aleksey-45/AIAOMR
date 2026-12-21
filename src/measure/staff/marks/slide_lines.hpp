#pragma once

// 滑线几何候选：整格细直线连通域的拟合/合并，不含符头锚定与语义判定。
// 坐标是 staff 裁片像素；长度/角度阈值单位 deg（五线间距）。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 滑线直线性用 90 分位垂距（抗笔画端部 1–2px 毛刺/临时记号残边）。
// 实测 v4 deg≈24：直滑线/被 ♯ 打断的残段 p90≈1.8–2.1px，浅弧顶片段 p90≈3.6px。
inline constexpr double kSlideResidualPercentileRatio = 0.90;

// 一个通过直线形态闸的滑线候选（整格裁片坐标，points 左→右）。
struct SlideLineSegment {
    common::Rect box;
    std::vector<common::PointF> points;
    double residual{0.0};
};

// 从整格 mask 的 8 连通域里找细直线候选：尺寸/填充率/厚度/角度门 + 90 分位残差。
std::vector<SlideLineSegment> fit_slide_lines(const cv::Mat& mask, double deg,
                                              const StaffSymbolOptions::Slides& options);

// 共线残段合并：同一格内同一直线、间隔 <= merge_gap_deg 的候选拼成一条。
void merge_collinear_slide_lines(std::vector<SlideLineSegment>& segments, double deg,
                                 const StaffSymbolOptions::Slides& options);

} // namespace aiaomr::measure::detail::staff
