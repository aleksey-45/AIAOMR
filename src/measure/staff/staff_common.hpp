#pragma once

// measure/staff 内部共享：灰度/二值/统计/几何低层工具与独立任务 worker 池；只允许本目录 include。
#include <cstddef>
#include <functional>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../internal/image.hpp"
#include "../internal/dot_scan.hpp"

namespace aiaomr::measure::detail::staff {

// 灰度与 Otsu/墨图原语共用 measure::detail 的一份实现；保留 staff:: 名字给现有调用方。
using ::aiaomr::measure::detail::to_gray;

// 已擦纯谱线字形墨图上的小圆点候选（实现留在 marks/dot_scan.cpp；音符/休止附点共用）。
std::vector<DotCandidate> collect_dot_candidates_from_ink(const cv::Mat& glyph_ink, double deg,
                                                          const StaffSymbolOptions::Dots& options);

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
cv::Mat glyph_ink_without_staff_lines(const cv::Mat& binary, const std::vector<float>& staff_lines);

// 墨迹（非 0 像素）的紧 bbox；无墨迹返回空 Rect。只用于把全图连通域的输入裁到有效
// 区域（坐标仍按原图返回），不改变任何判定。
common::Rect ink_bounding_rect(const cv::Mat& binary);

// 两个框的交集面积 / 较小框面积；无交集为 0。合并/去重共用这一口径。
double rect_overlap_ratio(const common::Rect& left, const common::Rect& right);

// 独立任务（如互不相干的相邻对）的小 worker 池：与 api/parallel_cells.hpp 同口径
// （AIAOMR_THREADS 可覆盖，默认 min(hardware, 8)，1 退回串行）；结果顺序由调用方按 index 回填。
// 供不能 include api 内部头的 staff 子模块复用。
void parallel_for_pairs(std::size_t pairs, const std::function<void(std::size_t)>& body);

}  // namespace aiaomr::measure::detail::staff
