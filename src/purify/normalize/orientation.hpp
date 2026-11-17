#pragma once

// normalize/orientation：方向统一。
// common::decode_image 已返回 RGB 且不携带 EXIF 方向，所以正常路径只做校验/透传；
// rotate_quarter 提供确定性的 90/180/270 旋转，供测试与未来 EXIF 接入复用。

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

enum class QuarterTurn { k0, k90, k180, k270 };   // 顺时针

// 校验并统一 RGB；无方向元数据时等价于透传。失败返回 E_IMAGE_INVALID。
Result<common::Image> orient(const common::Image& image);

// 顺时针旋转 90/180/270 度；k0 返回拷贝。不插值（像素无损）。
common::Image rotate_quarter(const common::Image& image, QuarterTurn turn);

}  // namespace aiaomr::purify::detail
