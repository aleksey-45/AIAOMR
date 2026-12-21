#pragma once

// TAB 滑音斜线检测（M3c）：数字块左/右的短斜线（`/`、`\`）。纯几何、无模型、无 IO；
// 参照只读 archive/.../locate/tab/slides.py，判据按旧 v0 口径：TAB 带二值 ink 上 Hough 找
// 20°–75°、长 ≥0.5 弦距的短线段，把落在数字块内部的（数字笔画）剔除，再按水平间隙/纵向
// 偏差关联到最近的数字块；同块同侧只留最长。
//
// 坐标/单位：输入 image 与 tab_lines 是同一个 TAB 输入图（裁片像素）；TabBlock.box 也在
// 该图坐标。所有长度阈值以 TAB 弦距 spacing（px）为单位，角度单位是度。
// 内部头，只允许 src/measure/ 内 include。

#include <cstdint>
#include <optional>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "tab_digits.hpp"

namespace aiaomr::measure::detail {

// 一条斜线相对数字块的位置与方向（几何事实；语义映射见 slide_kind_for）。
struct TabSlide {
    int block_index{-1};             // 对应 blocks 下标
    bool side_left{false};           // true = 斜线在数字左侧，false = 右侧
    bool up{false};                  // true = 从左到右抬升（y 变小）
    common::Rect box;                // 斜线段外接框（输入图像素）
    std::vector<common::PointF> ink; // 沿斜线采到的墨迹折线点（输入图像素）
    double length_deg{0.0};          // 斜线长度 / TAB 弦距
};

// 斜线方向 → 滑音类型：左+up=滑入 from below，左+down=from above，
// 右+up=滑出 upwards，右+down=downwards。shift/legato 没有字母证据，不在此映射（不猜）。
std::optional<SlideKind> slide_kind_for(bool side_left, bool up);

// M-79：邻域扩展图的斜线框映射回本格后是否接受。完全落在本格内（Hough 随机性补检）直接
// 接受；落在左/右邻域条的只接受与本格边界带（±2px）相交的截断斜线，完全在邻域且距边界
// >2px 的邻格内部滑线不接受。
bool margin_slide_accepted(const common::Rect& box, int image_width);

// 纯几何检测内核：ink_mask 是 TAB 带的二值图（width x height，非零=墨；行 0 对应输入图
// 的 y=band_top），blocks 是同一输入图里的数字块。返回按 (block_index, side) 排好序的
// 斜线；inputs 非法时返回空（不猜，不报错）。
std::vector<TabSlide> detect_slides_in_ink(const std::vector<uint8_t>& ink_mask, int width,
                                           int height, int band_top,
                                           const std::vector<TabBlock>& blocks, double spacing,
                                           const MeasureThresholds::TabSlides& thresholds);

// TAB 滑音斜线沿墨迹追踪（tab_slide_tracking.cpp）：Hough 在 10–20° 浅斜线上只报出靠近一端
// 的一小段，沿原斜率窄带把线段补到真实墨迹端点，再做数字关联/两侧块检查。
// 坐标：TAB 带内像素（y 相对 band_top）；长度单位 spacing（弦距）。
inline constexpr double kInkTrackHalfWidthDeg = 0.18;
inline constexpr double kSlideContinuationMaxDeg = 2.5;
struct TabSlideSegment {
    int x1{0};
    int y1{0};
    int x2{0};
    int y2{0};
};
TabSlideSegment extend_tab_slide_along_ink(const std::vector<std::uint8_t>& ink_mask, int width,
                                           int height, const TabSlideSegment& segment,
                                           double spacing, double hough_gap_deg);

// 从 TAB 输入图生成 TAB 带二值 ink 并检测斜线；供 read_measure 在 scan_tab_digits 之后调用。
// 前置：image 已校验、tab_lines 与 blocks 都来自同一张输入图；spacing>0。
std::vector<TabSlide> detect_tab_slides(const common::Image& image,
                                        const std::vector<float>& tab_lines,
                                        const std::vector<TabBlock>& blocks, double spacing,
                                        const MeasureThresholds& thresholds);

} // namespace aiaomr::measure::detail
