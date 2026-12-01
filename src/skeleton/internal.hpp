#pragma once

// skeleton 内部 umbrella：按职责拆分后的转发头，只为保持既有 include 方继续编译。
// 新代码请直接 include 需要的子头（src/skeleton/internal/*.hpp），不要再经本头取声明。
// 子头职责：
//   image.hpp            灰度页/横线 run/裁片等图像原语；
//   system_detect.hpp    五线/TAB 组与小节框检测、crop/header 切分辅助；
//   structure_marks.hpp  小节线/反复/ending/导航等结构记号与 api 落表规则；
//   row_order.hpp        V 视频按行首印刷号排序 system 行的纯数值规则；
//   printed.hpp          印刷小节号链与多小节休止计数；
//   header.hpp           系统 header（谱号/调号/拍号）与签名字形/拍号事件。

#include "internal/header.hpp"
#include "internal/image.hpp"
#include "internal/printed.hpp"
#include "internal/row_order.hpp"
#include "internal/structure_marks.hpp"
#include "internal/system_detect.hpp"
