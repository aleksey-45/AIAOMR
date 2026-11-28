#pragma once

// stitch/system：V 视频截图的“系统带级”拼接。
// 先用水平长线找每个系统（五线+TAB + 上方印刷号），再按系统带做 NCC 对齐；
// 相邻帧重复的系统带直接丢弃，不再依赖整帧边缘重叠。只服务 V，默认关闭。

#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "overlap.hpp"

namespace aiaomr::purify::detail {

struct SystemBand {
    int y0{0};        // 页面坐标，含上方印刷号/符干白边
    int y1{0};        // 页面坐标，含 TAB 下方白边
    int core_y0{0};   // 系统线块核心（仅五线+TAB），用于相邻帧 NCC 匹配
    int core_y1{0};
    int staff_lines{0};   // 五线块的行数（正常 5）
    int tab_lines{0};     // TAB 块的行数（正常 4–6）；0 表示没检测到第二块
    // 两个线块内部各线行的中心 y（自上而下）。布局配对按声明取用，避免二次扫描；
    // 第二块不存在时 second_line_centers 为空。
    std::vector<int> first_line_centers;
    std::vector<int> second_line_centers;
    int first_line{0};    // 带内第一根线（五线的最上线）的行号；被帧顶切时用来跳过残缺的行
    long top_ink{0};      // 带上方白边里的墨迹量（超高音符/符梁；截断帧会偏少）
    long bottom_ink{0};   // 带下方白边里的墨迹量
};

// 系统带级拼接：输入已按时间顺序的 V 帧（同宽），输出一页或多页。
// 检测失败（<2 个系统）返回空 pages，调用方回退到 stitch_sequence。
StitchOutput stitch_systems(std::span<const common::Image> images,
                            std::span<const Mask> masks, const PurifyOptions& options);

}  // namespace aiaomr::purify::detail
