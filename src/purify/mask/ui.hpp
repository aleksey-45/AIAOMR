#pragma once

// mask/ui：检测视频 UI/播放器/滚动条/固定色块，输出“无证据”掩码。
// 只标记 255 不修改像素；判不准宁可少标（保守），覆盖率过高时由调用方 warning。

#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

struct UiMaskResult {
    Mask mask;
    // 掩码并集矩形（全帧坐标：行带整宽、列带整高）。覆盖率、包围盒和抹白/裁剪都从
    // 这一份几何派生；不要求 mask 时不必落整张 W*H 掩码。
    std::vector<common::Rect> rects;
    common::Rect bbox;
    double coverage{0.0};
};

// 按帧独立检测；build_mask 为 true 时同时返回与 image 同尺寸的掩码。
UiMaskResult detect_ui_mask(const common::Image& image, bool build_mask = true);

}  // namespace aiaomr::purify::detail
