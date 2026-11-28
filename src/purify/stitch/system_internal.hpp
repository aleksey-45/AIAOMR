#pragma once

// stitch/system_internal：system.cpp（拼接主流程）与 system_seam.cpp（接缝检测/裁边/去重）
// 共用的内部类型与函数。只在 src/purify/ 内使用，不属于 public API。

#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "system.hpp"

namespace aiaomr::purify::detail {

// 一帧的系统带 + 每个带的灰度缩略（相邻帧 NCC 匹配用）。
struct FrameBands {
    std::vector<SystemBand> bands;
    std::vector<GrayImage> samples;   // 每个 band 的灰度缩略（匹配用）
    bool ok{false};
};

// 检测一帧的系统带并裁出匹配缩略；不足 2 个可用带时 ok=false。
FrameBands extract_bands(const common::Image& image);

// 行模式（row_mode）用：按线距结构判定 staff/TAB 线块再配对成带，而不是按页高比例 gap。
// V 截图帧顶常切在 TAB 区域，比例 gap 会把“上一行残 TAB + 下一行 staff”错配成一条带；
// 结构判定按块内线距区分 staff≈1.0s / TAB≈1.5s，只把 staff 块与紧随其后的 TAB 块配对，
// 孤立 TAB 块单独成带（也就是被帧顶切剩的下半行）。至少 1 个带即 ok=true。
FrameBands extract_bands_structured(const common::Image& image);

// 两个匹配缩略图（同宽、尺寸可不同）的归一化互相关；取公共行数从顶部对齐，
// 内部先缩到固定宽度。任一方空白/过小返回 -1。
double band_sample_ncc(const GrayImage& upper, const GrayImage& lower);

// 取相邻帧的重叠系统带数：后帧前 k 个系统带与前帧最后 k 个一一对应。
int overlap_band_count(const FrameBands& upper, const FrameBands& lower);

// 按系统带裁出整页宽的 RGB 图；带外未覆盖区域补白。
common::Image crop_band_image(const common::Image& image, const SystemBand& band,
                              int page_width);

// 按系统带裁出整页宽的掩码；尺寸不匹配时返回空白掩码。
Mask crop_band_mask(const Mask& mask, const SystemBand& band, int page_width);

// 相邻帧重叠带里是否应选下一帧的版本（更完整时替换）。
bool lower_band_preferred(const SystemBand& upper, const SystemBand& lower);

// [y0, y1) 行区间里的谱线中心：暗像素占宽 >= 35% 的行按相邻 <= 3px 聚类，取簇中心。
// P2.5 跨帧合并用线网格对齐；不做任何灰度相关，只依赖“整行都是线”的行投影。
std::vector<int> line_centers(const GrayImage& gray, int y0, int y1);

// 从 [lo, hi) 行区间向上找内容块起点：hi 为内容块底部（不含），遇到连续 blank_run 行
// 无墨迹即停。返回内容块首行；没有内容时返回 hi。
int find_content_top(const GrayImage& gray, int lo, int hi);

// 行内“线行”计数（暗像素占宽比例 >= 0.35）；用于合并带上部缺失带的 staff 线数校验。
int count_line_rows(const GrayImage& gray, int y0, int y1);

}  // namespace aiaomr::purify::detail
