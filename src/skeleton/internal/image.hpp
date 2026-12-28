#pragma once

// skeleton 内部图像原语：灰度页/横线 run/裁片与墨迹范围。
// 只依赖 common 值类型，不依赖任何 skeleton 业务类型；system/crop/measure_split/meta 各子模块
// 都直接 include 本头拿图像底层工具，不再经 internal.hpp 总头。
// 坐标均为 purified page 虚拟坐标；不跨层暴露。
// T2 系统直供：Gray 可以是虚拟页上的“窗口”——width/height 仍是虚拟页宽高（坐标系），
// pixels 只存本系统条（或整页）的像素，origin_y 是存储首行在虚拟页中的 y。窗口外 at()
// 按纸底 255 处理；raw 访问（row()/pixels）必须只读写 holds_row() 为真的行。

#include <cstddef>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::skeleton::detail {

struct Gray {
    int width{0};
    int height{0};
    std::vector<uint8_t> pixels;
    int origin_y{0}; // 存储首行的虚拟页 y；整页=0，系统条=page_rect.y
    int stored_height() const {
        return width > 0 && pixels.size() % static_cast<std::size_t>(width) == 0
                   ? static_cast<int>(pixels.size() / static_cast<std::size_t>(width))
                   : 0;
    }
    int storage_bottom() const {
        return origin_y + stored_height();
    }
    bool holds_row(int y) const {
        return y >= origin_y && y < storage_bottom();
    }
    bool empty() const {
        if (width <= 0 || height <= 0 || pixels.empty()) {
            return true;
        }
        if (pixels.size() % static_cast<std::size_t>(width) != 0) {
            return true;
        }
        return origin_y < 0 || stored_height() <= 0 || storage_bottom() > height;
    }
    uint8_t at(int x, int y) const {
        if (x < 0 || x >= width || !holds_row(y)) {
            return 255;
        }
        return pixels[static_cast<std::size_t>(y - origin_y) * width + static_cast<std::size_t>(x)];
    }
    const uint8_t* row(int y) const {
        return pixels.data() + static_cast<std::size_t>(y - origin_y) * width;
    }
    std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y - origin_y) * width + static_cast<std::size_t>(x);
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

// 虚拟页坐标下的 RGB 像素窗口（整页路径 origin=0；系统条路径 origin=page_rect 左上角）。
// page 路径与系统路径共用后续所有检测，只在这里把 page 坐标平移回存储像素。
struct RgbView {
    const common::Image* image{nullptr};
    int origin_x{0};
    int origin_y{0};
    int page_width{0}; // 虚拟页宽；0=image->width（整页）
    bool empty() const {
        return image == nullptr || image->empty();
    }
    int width() const {
        return page_width > 0 ? page_width : (image != nullptr ? image->width + origin_x : 0);
    }
    int channels() const {
        return image != nullptr ? image->channels : 0;
    }
    // 虚拟 page 坐标像素；窗口外返回 nullptr。
    const uint8_t* pixel(int x, int y) const {
        if (image == nullptr || x < origin_x || y < origin_y || x >= origin_x + image->width ||
            y >= origin_y + image->height) {
            return nullptr;
        }
        return image->pixel(x - origin_x, y - origin_y);
    }
    common::Image crop(const common::Rect& rect) const {
        if (image == nullptr) {
            return {};
        }
        return common::crop_region(
            *image, common::Rect{rect.x - origin_x, rect.y - origin_y, rect.width, rect.height});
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
