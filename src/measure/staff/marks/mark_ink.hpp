#pragma once

// staff 记号检测共用墨图：一次去掉谱线，并抹掉符干/横梁/符尾框。
// 弧线还需要 bridge_stem_gaps 把被符干框切断的墨重新接回；滑线不需要。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// line_mask 非空时复用调用方已建好的纯谱线掩码（同 ink/staff_lines），避免重算。
cv::Mat clean_staff_marks(const cv::Mat& ink, const std::vector<float>& staff_lines,
                          const std::vector<Stem>& stems, const std::vector<BeamMark>& beams,
                          const std::vector<FlagMark>& flags, const cv::Mat* line_mask = nullptr);

// 在抹除后的符干框两侧，若同一行在半径内都有墨，就把中间补回；只补“两侧都有墨”的行。
void bridge_stem_gaps(cv::Mat& clean, const std::vector<Stem>& stems, double deg);

} // namespace aiaomr::measure::detail::staff
