#pragma once

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 从无梁 stem 自由端向右侧提取真实符尾连通块；写回 stem.flag_hooks 和 flags。
// 不修改输入墨迹；只对 beam_layers==0 的 stem 工作。
// line_mask：调用方已建好的纯谱线掩码（同 binary/staff_lines），避免重复测量/擦线。
void detect_flags(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                  std::vector<Stem>& stems, const StaffSymbolOptions::Flags& options,
                  std::vector<FlagMark>& flags, const cv::Mat& line_mask);

// 符尾钩间白区是否成立：白区厚度按 deg 归一（真符尾钩间白区约 0.33–0.42deg），
// 黑笔画厚度只作“可测”下限。三个量都先按 deg 归一/换算，P 归一化到任意 deg 后同一含义；
// 用 white/dark 厚度比值会随光栅化漂移（低分辨率 dark 厚度被 2×distanceTransform 放大）。
bool flag_bay_thickness_accepted(double bay_thickness_px, double barrier_thickness_px, double deg,
                                 const StaffSymbolOptions::Flags& options);

} // namespace aiaomr::measure::detail::staff
