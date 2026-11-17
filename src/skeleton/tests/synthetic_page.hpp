#pragma once

// skeleton 测试用合成页工厂：直接构造 common::Image / purify::PurifiedSet，
// 不引入外部图片 fixture（与 purify/tests/synthetic.hpp 同思路）。

#include <algorithm>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::skeleton::test {

struct PageSpec {
    int width{800};
    int height{420};
    int staff_x0{40};
    int staff_x1{760};
    int staff_top{60};
    int staff_spacing{10};   // 五线间距 px
    int tab_gap_lines{25};   // 五线最后一根到 TAB 第一根的间距 px
    int tab_spacing{15};     // TAB 弦间距 px
    int tab_strings{4};
    std::vector<float> bar_x;   // 小节线 x（页面坐标），画在 TAB 带内
};

inline common::Image make_rgb(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    return image;
}

inline void fill_rect(common::Image& image, int x, int y, int w, int h, uint8_t value) {
    for (int row = std::max(0, y); row < std::min(image.height, y + h); ++row) {
        uint8_t* pixels = image.row(row);
        for (int col = std::max(0, x); col < std::min(image.width, x + w); ++col) {
            pixels[col * 3] = value;
            pixels[col * 3 + 1] = value;
            pixels[col * 3 + 2] = value;
        }
    }
}

// 画"五线谱 + TAB + 小节线"的最小可检页：小节线贯穿 TAB 带（class-3 主流刻印）。
inline common::Image make_score_page(const PageSpec& spec) {
    common::Image image = make_rgb(spec.width, spec.height);
    for (int line = 0; line < 5; ++line) {
        const int y = spec.staff_top + line * spec.staff_spacing;
        fill_rect(image, spec.staff_x0, y, spec.staff_x1 - spec.staff_x0, 2, 0);
    }
    const int tab_top = spec.staff_top + 4 * spec.staff_spacing + spec.tab_gap_lines;
    for (int line = 0; line < spec.tab_strings; ++line) {
        const int y = tab_top + line * spec.tab_spacing;
        fill_rect(image, spec.staff_x0, y, spec.staff_x1 - spec.staff_x0, 2, 0);
    }
    const int tab_bottom = tab_top + (spec.tab_strings - 1) * spec.tab_spacing;
    for (const float x : spec.bar_x) {
        fill_rect(image, static_cast<int>(x + 0.5f), tab_top, 2, tab_bottom - tab_top + 2, 0);
    }
    return image;
}

inline purify::PurifiedSet make_purified_set(const common::Image& image) {
    purify::PurifiedSet set;
    purify::PurifiedPage page;
    page.image = image;
    page.content = common::Rect{0, 0, image.width, image.height};
    page.index = 0;
    page.source_id = "synthetic";
    set.pages.push_back(std::move(page));
    set.report.output_pages = 1;
    return set;
}

// 两个系统、每系统 3 格的页面（build_skeleton 契约/确定性测试用）。
inline purify::PurifiedSet make_two_system_page() {
    PageSpec spec;
    spec.width = 800;
    spec.height = 520;
    spec.bar_x = {40.0f, 280.0f, 520.0f, 760.0f};
    common::Image image = make_score_page(spec);
    // 第二个系统：复制第一系统的横线区到下方（整体下移 250px）。
    for (int y = 0; y < 120; ++y) {
        const uint8_t* source = image.row(spec.staff_top + y);
        uint8_t* target = image.row(spec.staff_top + 250 + y);
        std::copy(source, source + static_cast<std::size_t>(spec.width) * 3, target);
    }
    purify::PurifiedSet set = make_purified_set(image);
    return set;
}

}  // namespace aiaomr::skeleton::test
