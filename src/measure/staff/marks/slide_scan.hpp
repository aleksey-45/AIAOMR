#pragma once

// staff 侧滑音斜线：与 connector（tie/slur 弧）分开扫描。输入是去谱线/符干/梁/尾后的墨图；
// 只输出贴住至少一个符头的斜线段，不猜方向/时值。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

void detect_staff_slides(const cv::Mat& ink, double deg, const std::vector<float>& staff_lines,
                         const std::vector<NoteHead>& heads, const std::vector<Stem>& stems,
                         const std::vector<BeamMark>& beams, const std::vector<FlagMark>& flags,
                         const StaffSymbolOptions::Slides& options, std::vector<StaffSlide>& out);

} // namespace aiaomr::measure::detail::staff
