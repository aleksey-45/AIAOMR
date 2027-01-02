#pragma once

// purify 层内部图像/页面算子与 options 夹取（不属于 public API）。只依赖 common 与标准库。
// 图像坐标一律“页面坐标”：x 向右、y 向下，矩形 [x0,y0,x1,y1)。

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

// 8-bit 灰度图；内部分析统一用它，避免跨文件暴露 cv::Mat。
struct GrayImage {
    int width{0};
    int height{0};
    std::vector<uint8_t> pixels;

    bool empty() const {
        return width <= 0 || height <= 0 ||
               pixels.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    }
    std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
               static_cast<std::size_t>(x);
    }
    uint8_t at(int x, int y) const { return pixels[index(x, y)]; }
};

// 统一为 RGB 8-bit（灰度输入复制为三通道）。调用方保证已通过 common::validate_image。
common::Image to_rgb(const common::Image& image);

// 3 通道按 BT.601 转灰度；1 通道直接复制。
GrayImage to_gray(const common::Image& image);

// 等比降采样到最长边 <= max_side_px（面积平均；不放大）。不缩放时返回拷贝。
common::Image downscale_rgb(const common::Image& image, int max_side_px);
GrayImage downscale_gray(const GrayImage& gray, int max_side_px);

// 缩放到指定宽高（缩小用面积平均，放大用双线性；确定性）。
common::Image resize_rgb(const common::Image& image, int width, int height);
GrayImage resize_gray_to_width(const GrayImage& gray, int width);

// Otsu 阈值（0..255）；空白/单色图返回 0，调用方按“无墨迹”处理。
int otsu_threshold(const GrayImage& gray);

// 就地 3x3 中值去噪；3 通道/灰度都支持，边界复制。
void median_denoise(common::Image& image);

common::Image crop_image(const common::Image& image, const common::Rect& rect);

// 计算灰度图中每行/列低于 threshold 的像素数；roi 之外不统计。
struct InkCounts {
    std::vector<int> rows;   // 长度 = roi.height
    std::vector<int> cols;   // 长度 = roi.width
};
InkCounts count_ink(const GrayImage& gray, int threshold, const common::Rect& roi);

// 逐行统计暗像素数（几何行扫描用）：gray < threshold，gray == threshold 的稀疏边界像素
// 按 luma_rgb 复核（与 to_gray 后逐像素谓词一致）；threshold 须在 1..255。
std::vector<int> count_dark_rows(const common::Image& image, const GrayImage& gray, int threshold);

// 线中心序列相邻间距的中位数；少于 2 根线返回 0（无法判型）。system 判型与跨帧合并共用。
double median_spacing(std::span<const int> centers);

// 矩形按比例缩放并夹到页内；空结果返回空矩形。
common::Rect scale_rect(const common::Rect& rect, double scale_x, double scale_y, int max_width,
                        int max_height);

// options 字段统一夹到合理区间（坏配置不让流程崩）。
int effective_max_side(int max_side_px);
int effective_max_pages(int max_pages);
double effective_min_overlap(double min_overlap);
double effective_content_margin(double content_margin);

}  // namespace aiaomr::purify::detail
