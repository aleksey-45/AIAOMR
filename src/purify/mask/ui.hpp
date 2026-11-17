#pragma once

// mask/ui：检测视频 UI/播放器/滚动条/固定色块，输出“无证据”掩码。
// 只标记 255 不修改像素；判不准宁可少标（保守），覆盖率过高时由调用方 warning。

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

struct UiMaskResult {
    Mask mask;
    double coverage{0.0};
};

// 按帧独立检测；返回与 image 同尺寸的掩码。
UiMaskResult detect_ui_mask(const common::Image& image);


}  // namespace aiaomr::purify::detail
