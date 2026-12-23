#pragma once

// 输入尺度估计（task-82/86）：P/V 共用；供 p_flow 做 P 尺度归一化。
#include <optional>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// 估计页面谱线间距 px（deg）；无效返回 0。
double estimate_staff_spacing_px(const common::Image& image);

// 单帧输入尺度预处理结果：image 非空=该帧需替换为缩放后的副本；event 非空=V/S 尺度事件
// （P 不记事件）。未改尺寸时两者皆空，原图直接沿用。
struct InputScaleChange {
    std::optional<common::Image> image;
    std::optional<PurifyScaleEvent> event;
};

// 输入尺度预处理（借用/owned 批量入口共用）：先按 input_max_side 预降采样，再对 V/S 做
// [min,max] 线距归一化；只读原图。决策、事件字段与旧内联循环一致，便于 owned 路径原地
// 接管缩放结果、不保留第二份全帧拷贝。
InputScaleChange scale_input_frame(const common::Image& frame, int frame_index, PurifyClass cls,
                                   const PurifyOptions& options);

// 对一组帧原地重放同一输入尺度预处理（owned V 的 raw-deskew 回退重建有效帧用；事件丢弃）。
void scale_input_frames_in_place(std::vector<common::Image>& frames, PurifyClass cls,
                                 const PurifyOptions& options);

}  // namespace aiaomr::purify::detail
