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

} // namespace aiaomr::measure::detail::staff
