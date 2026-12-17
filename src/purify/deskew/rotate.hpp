#pragma once

// deskew/rotate：白底双三次旋转。
// correction_deg 与 estimate_skew_deg 返回值同一约定（正=逆时针）。

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// 旋转并扩成外接框；底色白（RGB 255）。零角度返回拷贝。
Result<common::Image> rotate_to_level(const common::Image& image, double correction_deg);

// 与 rotate_to_level 同核（白底双三次）但保持原画布尺寸与坐标（不扩边）：外露角填白。
// 用于 raw-deskew-before-clean 回退：倾斜 V 帧本身是整帧绕中心旋转且未扩边裁出来的，
// 反向等中心旋转能把内容恢复到原像素栅格（重采样相位不变），避免二次重采样把 3px
// 小节线打散成 2px 核心列而被骨架细线过滤误删；扩边旋转的亚像素平移会改变该相位。
Result<common::Image> rotate_to_level_in_place(const common::Image& image, double correction_deg);

// 用与 rotate_to_level 相同的仿射变换旋转页面 mask（最近邻；画布外 0=无证据）。
// width/height 是 mask 对应的原图尺寸；mask 为空或尺寸不符时返回同外接框尺寸的全 0 mask。
Result<Mask> rotate_mask_to_level(const Mask& mask, int width, int height, double correction_deg);

}  // namespace aiaomr::purify::detail
