#pragma once

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

// 附点（augmentation dot）候选与识别。候选是全图小圆点（擦谱线后连通块）；
// 音符附点关联右侧符头（含双附点），休止附点复用候选集合（见 rest_dots.cpp）。
// 共享候选核心：marks（音符）与 rest（休止）共用；实现留在 staff/marks/dot_scan.cpp
// （原路径由 C4 registry 行引用锁定，模块归属按 shared 检查）。

namespace aiaomr::measure::detail::staff {

struct DotCandidate {
    common::Rect box;
    int ink_area{0};        // 连通域真实墨像素数（CC_STAT_AREA）
    double fill_ratio{0.0}; // ink_area / 外接框面积（真实填充率，0..1）
    double center_x{0.0};
    double center_y{0.0};
    bool used{false};
};

// 全图小圆点候选：尺寸/面积/长宽比/填充率过滤，坐标在 binary 坐标系；返回顺序即连通域
// 扫描顺序（音符附点距离相等时按此原始顺序取 tie）。
// 填充率 = 连通域真实墨面积 / 外接框面积，不是 bbox 面积比自身。
std::vector<DotCandidate> collect_dot_candidates(const cv::Mat& binary, double deg,
                                                 const std::vector<float>& staff_lines,
                                                 const StaffSymbolOptions::Dots& options);

void detect_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                 std::vector<NoteHead>& noteheads, const StaffSymbolOptions::Dots& options,
                 std::vector<DotMark>& dots);

// 已收集候选的和弦级关联：同 stem 组成员共享组内最右头作为 dot 列水平锚点（按 y 匹配到
// 各成员）；stems 为空时退化为逐头窗口。调用方负责候选形状/尺寸门。
void detect_dots(std::vector<DotCandidate> candidates, double deg, std::vector<NoteHead>& noteheads,
                 const std::vector<Stem>& stems, const StaffSymbolOptions::Dots& options,
                 std::vector<DotMark>& dots);

} // namespace aiaomr::measure::detail::staff
