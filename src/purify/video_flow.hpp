#pragma once

// V 类流程：帧序/去重/拼接。
#include <span>

#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"

namespace aiaomr::purify::detail {

// music ROI 检测（V 有序路径前置清理；测试可直接验证线组检测/回退）：
// 返回空矩形=检测不到线组或 ROI 过小；spacing_out=线距 px，outside_ink_out=ROI 外暗像素数。
common::Rect detect_music_roi(const common::Image& image, int* spacing_out,
                              int* outside_ink_out);

Result<PurifiedSet> purify_video(std::span<const common::Image> frames,
                                 const recognition::ImageProfile& profile,
                                 const PurifyOptions& options);

}  // namespace aiaomr::purify::detail
