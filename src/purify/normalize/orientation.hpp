#pragma once

// normalize/orientation：方向统一。
// common::decode_image 已返回 RGB 且不携带 EXIF 方向，所以正常路径只做校验/透传。

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

using common::Result;

// 校验并统一 RGB；无方向元数据时把已拥有的帧原样移出（调用方 move 进来即可零拷贝透传）。
// 失败返回 E_IMAGE_INVALID。
Result<common::Image> orient(common::Image image);

}  // namespace aiaomr::purify::detail
