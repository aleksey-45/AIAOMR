#pragma once

// measure/staff 内部：横梁检测（从 stem 自由端向符头扫；近平行四边形 + 跨 stem 贡献）。
// 只允许 src/measure/staff/ 内 include。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 输入只读二值图（255=墨）与 stems；输出 beams，并写回每个 stem 的 beam_layers。
// 不擦线、不擦 stem、不扫整幅；所有长度阈值由 options 以 deg 给出。
// ink_float（0=纸，1=墨；可为空）用于区分「厚单梁」和「两条梁线粘连」：
// 二值图上两者都是一条实心厚带，只有灰度剖面里的浅谷能数出两条梁线。
// staff_lines 保留在签名里供调用方兼容，当前模型不再用它做局部 retry。
void detect_beams(const cv::Mat& binary, const cv::Mat& ink_float, double deg,
                  const std::vector<float>& staff_lines, std::vector<Stem>& stems,
                  const StaffSymbolOptions::Beams& options, std::vector<BeamMark>& beams);

// 兼容旧调用：没有灰度图时只按带数判层。
void detect_beams(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                  std::vector<Stem>& stems, const StaffSymbolOptions::Beams& options,
                  std::vector<BeamMark>& beams);

}  // namespace aiaomr::measure::detail::staff
