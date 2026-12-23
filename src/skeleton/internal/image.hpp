#pragma once

// skeleton 内部图像原语：灰度页/横线 run/裁片与墨迹范围。
// 只依赖 common 值类型，不依赖任何 skeleton 业务类型；system/crop/measure_split/meta 各子模块
// 都直接 include 本头拿图像底层工具，不再经 internal.hpp 总头。
// 坐标均为 purified page 坐标；不跨层暴露。

#include <cstddef>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::skeleton::detail {

struct Gray {
    int width{0};
    int height{0};
    std::vector<uint8_t> pixels;
    bool empty() const {
        return width <= 0 || height <= 0 ||
               pixels.size() != static_cast<std::size_t>(width) * height;
    }
    uint8_t at(int x, int y) const {
        return pixels[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }
};

struct LineRun {
    float center{0.0f};
    int top{0};
    int bottom{0};
    int row() const {
        return static_cast<int>(center + 0.5f);
    }
};

Gray to_gray(const common::Image& image);
common::Image crop_image(const common::Image& image, const common::Rect& rect);
// 光照/渐变归一化：按粗网格估纸底亮度并拉到统一纸底，让全局阈值在不同亮度区域含义一致。
// 纸底本来就均匀的页（网格亮度极差 < kFlattenMinSpread）原样返回，不产生任何像素改动。
void flatten_illumination(Gray& gray);
double adaptive_cut(const Gray& gray);
// 生产入口：光照归一化 + 页级 cut 一次完成（等价于先 flatten_illumination 再 adaptive_cut）。
// 两者共享直方图扫描：纸底均匀的页一遍得 cut，需归一化的页在变换 pass 顺带统计新阈值。
double flatten_and_adaptive_cut(Gray& gray);
std::vector<LineRun> line_runs(const Gray& gray, double cut);
std::vector<int> ink_extents(const Gray& gray, double cut);

} // namespace aiaomr::skeleton::detail
