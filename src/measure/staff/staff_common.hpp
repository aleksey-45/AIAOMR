#pragma once

// measure/staff 内部共享：灰度/二值/统计/几何低层工具。只放无业务判据的图像与统计辅助，
// 供 staff_symbols.cpp 与 stem_scan.cpp 共用；只允许 src/measure/staff/ 内 include。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

cv::Mat to_gray(const common::Image& image);

// Otsu 反相二值：255 = 墨。
cv::Mat binary_ink(const cv::Mat& gray);

// Otsu 强墨 + 与强墨 8 连通的弱墨（hysteresis）：实扫/视频帧的笔画边缘是抗锯齿灰，
// 单用 Otsu 会把边缘切掉（同一字形 coverage 从 1.0 掉到 0.7 左右），
// 而孤立的水印/压缩晕边不会被弱墨连通补回。
cv::Mat binary_ink_hysteresis(const cv::Mat& gray, double weak_ratio = 0.4);

double median(std::vector<double> values);

bool is_dark(const cv::Mat& binary, int x, int y);

// 五线谱线：统一的“避谱线”入口。不要在本文件的调用方各写一套。
bool is_staff_line_row(int y, const std::vector<float>& staff_lines, double tol_px = 1.0);

// 实测谱线光栅厚度（M6）：在谱线行附近按列找竖向暗 run，取 run 厚度的中位（先剔除
// 跨符干/符头的粗 run 再取近中位）。px 为像素厚度，deg = px / staff spacing（行距）。
// 样本不足时返回 px=0（调用方回退旧默认）。
struct StaffLineThickness {
    double px{0.0};
    double deg{0.0};
    int samples{0};
};
StaffLineThickness measure_staff_line_thickness_px(const cv::Mat& binary,
                                                   const std::vector<float>& staff_lines);

// 由实测厚度推导擦除参数：tol=max(1.0, 0.5*px)、max_thickness=max(3, round(1.5*px))；
// 测不到（px<=0）时回退旧默认 1.0px / 3px。厚线不会再被固定 3px 卡住或误擦。
struct StaffLineMaskParams {
    double tol_px{1.0};
    int max_thickness{3};
};
StaffLineMaskParams staff_line_mask_params(const StaffLineThickness& thickness);

// 只标“纯谱线像素”：在谱线行上、且该像素的竖向暗 run <= max_thickness。
// 符干/符头/符尾穿过谱线时竖向 run 更厚，不会被标成谱线，避免把真实字形切掉。
// tol_px<=0 或 max_thickness<=0 时按 measure_staff_line_thickness_px 实测自动取值。
cv::Mat pure_staff_line_mask(const cv::Mat& binary, const std::vector<float>& staff_lines,
                             double tol_px = -1.0, int max_thickness = 0);

// 去掉纯谱线像素后的字形墨图（临时记号/附点/休止附点共用）。
cv::Mat glyph_ink_without_staff_lines(const cv::Mat& binary,
                                      const std::vector<float>& staff_lines);

// 两个框的交集面积 / 较小框面积；无交集为 0。合并/去重共用这一口径。
double rect_overlap_ratio(const common::Rect& left, const common::Rect& right);

}  // namespace aiaomr::measure::detail::staff
