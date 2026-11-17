#pragma once

// measure 节奏几何（M3c）内部栅格原语：灰度/二值化/行游程/连通域。
// 只用标准库与 common::Image，不引入 OpenCV（measure 层不依赖它，保证确定性）。
// 坐标系：裁片左上角原点、像素；x 向右、y 向下。

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::measure::detail::rhythm {

struct GrayImage {
    int width{0};
    int height{0};
    std::vector<uint8_t> gray;   // 0=黑、255=白

    bool empty() const { return width <= 0 || height <= 0 || gray.empty(); }
    uint8_t at(int x, int y) const {
        return gray[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(x)];
    }
};

struct BinaryImage {
    int width{0};
    int height{0};
    std::vector<uint8_t> ink;   // 1=墨迹

    bool empty() const { return width <= 0 || height <= 0 || ink.empty(); }
    std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
               static_cast<std::size_t>(x);
    }
    uint8_t at(int x, int y) const { return ink[index(x, y)]; }
    void set(int x, int y, uint8_t value) { ink[index(x, y)] = value; }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
};

// 半开区间 [y0, y1)：一条横向检测带。
struct Band {
    int y0{0};
    int y1{0};

    bool empty() const { return y1 <= y0; }
    int height() const { return y1 - y0; }
};

// 一行里的一段连续墨迹（闭区间 [x0, x1]）。
struct Run {
    int x0{0};
    int x1{0};

    int width() const { return x1 - x0 + 1; }
};

GrayImage to_gray(const common::Image& image);

// Otsu 全局阈值（0..255）：返回"墨迹上限"，暗于它的像素算墨迹。
uint8_t otsu_cut(const GrayImage& gray);

// cut 给的阈值把像素分成墨迹/背景；invert 为真时反过来（少见）。
BinaryImage binarize(const GrayImage& gray, uint8_t cut);

// 一行内 [x_begin, x_end) 的连续墨迹段（闭区间）；空行返回空 vector。
std::vector<Run> row_runs(const BinaryImage& binary, int y, int x_begin, int x_end);

// 把 [y0, y1) 行整行抹白（擦谱线用）。
void erase_rows(BinaryImage& binary, int y0, int y1);

struct Component {
    int x0{0};          // bbox 左上（含）
    int y0{0};
    int x1{0};          // bbox 右下（含）
    int y1{0};
    int area{0};
    std::vector<uint8_t> mask;   // (x1-x0+1) x (y1-y0+1)，1=墨迹

    int width() const { return x1 - x0 + 1; }
    int height() const { return y1 - y0 + 1; }
    bool empty() const { return width() <= 0 || height() <= 0; }
    uint8_t at(int x, int y) const {
        return mask[static_cast<std::size_t>(y - y0) * static_cast<std::size_t>(width()) +
                    static_cast<std::size_t>(x - x0)];
    }
    // 某一行（裁片 y）的墨迹左右边界（闭区间）；该行无墨迹返回 false。
    bool row_span(int y, int& left, int& right) const;
    // bbox 内墨迹占 bbox 面积的比例（0..1）。
    double fill() const;
};

// 8 连通域；只统计 bbox 与 band 相交的像素（band 是裁片 y 区间）。
// 结果按首次出现的扫描顺序（y 主序、x 次序）稳定排列。
std::vector<Component> connected_components(const BinaryImage& binary, const Band& band);

// 限定矩形窗口内的 8 连通域（窗口坐标越界自动裁剪）；窗口较小时比全带扫描便宜。
std::vector<Component> connected_components_rect(const BinaryImage& binary, int x0, int y0,
                                                 int x1, int y1);

// 两个 bbox 的 x 重叠比例（相对较窄者）；无重叠返回 0。
double x_overlap_ratio(const Component& first, const Component& second);

}  // namespace aiaomr::measure::detail::rhythm
