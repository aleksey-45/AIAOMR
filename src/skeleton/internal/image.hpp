#pragma once

// skeleton 内部图像原语：灰度页/横线 run/裁片与墨迹范围。
// 只依赖 common 值类型，不依赖任何 skeleton 业务类型；system/crop/measure_split/meta 各子模块
// 都直接 include 本头拿图像底层工具，不再经 internal.hpp 总头。
// 坐标均为 purified page 虚拟坐标；不跨层暴露。
// T2 系统直供：Gray 可以是虚拟页上的“窗口”——width/height 仍是虚拟页宽高（坐标系），
// 窗口行范围 [origin_y, origin_y+stored_height()) 是本系统条（或整页）；整页缓冲可按窗口
// 共享（shared_page，pixels 留空，shared_rows 为窗口行数），避免每个系统复制整页灰度；
// 未共享时 pixels 自持窗口行。窗口外 at() 按纸底 255 处理；raw 访问（row()/data()）必须
// 只读写 holds_row() 为真的行。

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::skeleton::detail {

struct Gray {
    int width{0};
    int height{0};
    std::vector<uint8_t> pixels;
    // 非空时行数据在 shared_page 的 [origin_y, origin_y + shared_rows)，pixels 为空；
    // 空时 pixels 自持 [origin_y, origin_y + stored_height()) 行。
    std::shared_ptr<std::vector<uint8_t>> shared_page;
    int shared_rows{0};
    int origin_y{0}; // 存储首行的虚拟页 y；整页=0，系统条=page_rect.y
    int stored_height() const {
        if (shared_page) {
            return shared_rows;
        }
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
        if (width <= 0 || height <= 0) {
            return true;
        }
        if (shared_page) {
            if (shared_rows <= 0 || shared_page->size() % static_cast<std::size_t>(width) != 0) {
                return true;
            }
            return origin_y < 0 || storage_bottom() > height ||
                   shared_page->size() <
                       static_cast<std::size_t>(storage_bottom()) * static_cast<std::size_t>(width);
        }
        if (pixels.empty() || pixels.size() % static_cast<std::size_t>(width) != 0) {
            return true;
        }
        return origin_y < 0 || stored_height() <= 0 || storage_bottom() > height;
    }
    const uint8_t* data() const {
        if (shared_page) {
            return shared_page->data() +
                   static_cast<std::size_t>(origin_y) * static_cast<std::size_t>(width);
        }
        return pixels.data();
    }
    uint8_t* mutable_data() {
        if (shared_page) {
            return shared_page->data() +
                   static_cast<std::size_t>(origin_y) * static_cast<std::size_t>(width);
        }
        return pixels.data();
    }
    uint8_t at(int x, int y) const {
        if (x < 0 || x >= width || !holds_row(y)) {
            return 255;
        }
        return data()[index(x, y)];
    }
    const uint8_t* row(int y) const {
        return data() + static_cast<std::size_t>(y - origin_y) * static_cast<std::size_t>(width);
    }
    std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y - origin_y) * static_cast<std::size_t>(width) +
               static_cast<std::size_t>(x);
    }
};

// 虚拟页坐标下的 RGB 像素窗口（系统条路径 origin=page_rect 左上角）；只在这里把 page
// 坐标平移回存储像素。
struct RgbView {
    const common::Image* image{nullptr};
    int origin_x{0};
    int origin_y{0};
    bool empty() const {
        return image == nullptr || image->empty();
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
};

common::Image crop_image(const common::Image& image, const common::Rect& rect);
// 光照/渐变归一化：按粗网格估纸底亮度并拉到统一纸底，让全局阈值在不同亮度区域含义一致。
// 纸底本来就均匀的页（网格亮度极差 < kFlattenMinSpread）原样返回，不产生任何像素改动。
// 一次完成光照归一化与页级 cut：纸底均匀的页一遍得 cut，需归一化的页在变换 pass 顺带统计新阈值。
double flatten_and_adaptive_cut(Gray& gray);

} // namespace aiaomr::skeleton::detail
