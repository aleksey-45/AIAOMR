#pragma once

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

// 附点（augmentation dot）候选与识别。候选是全图小圆点（擦谱线后连通块）；
// 音符附点关联右侧符头（含双附点），休止附点复用候选集合（见 rest_dots.cpp）。
// 只允许 src/measure/staff/ 内 include。

namespace aiaomr::measure::detail::staff {

struct DotCandidate {
    common::Rect box;
    double center_x{0.0};
    double center_y{0.0};
    bool used{false};
};

// 全图小圆点候选：尺寸/面积/长宽比/填充率过滤，坐标在 binary 坐标系。
std::vector<DotCandidate> collect_dot_candidates(const cv::Mat& binary, double deg,
                                                 const std::vector<float>& staff_lines,
                                                 const StaffSymbolOptions::Dots& options);

void detect_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                 std::vector<NoteHead>& noteheads,
                 const StaffSymbolOptions::Dots& options, std::vector<DotMark>& dots);

}  // namespace aiaomr::measure::detail::staff
