#pragma once

// 符头对引导的 staff 侧滑线候选（内部）：在已抹掉谱线/符干/梁/尾/符头/临时记号框的
// pair_clean 上，按符头对 ROI 拟合细直线并贴两端符头。与单侧斜线路径（slide_scan.cpp）分开；
// 只输出两端都有不同符头的 StaffSlide，单侧/自配斜线留原 slides。
// 坐标：staff 裁片像素；长度/间隙阈值单位 deg（五线间距）。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

void detect_pair_slides(const cv::Mat& pair_clean, double deg, const std::vector<NoteHead>& heads,
                        const StaffSymbolOptions::Slides& options,
                        const std::vector<Accidental>& accidentals, std::vector<StaffSlide>& out);

} // namespace aiaomr::measure::detail::staff
