#pragma once

// measure/staff 内部：横梁检测（从 stem 自由端向符头扫；近平行四边形 + 跨 stem 贡献）。
// 只允许 src/measure/staff/ 内 include。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 输入只读二值图（255=墨）与 stems；输出 beams，并写回每个 stem 的 beam_layers。
// 不擦线、不擦 stem、不扫整幅；所有长度阈值由 options 以 deg 给出。
// staff_lines（相对二值图左上角）只用于“梁贴谱线导致过厚”的定向救援。
void detect_beams(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                  std::vector<Stem>& stems, const StaffSymbolOptions::Beams& options,
                  std::vector<BeamMark>& beams);

}  // namespace aiaomr::measure::detail::staff
