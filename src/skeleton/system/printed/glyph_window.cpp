#include "chain.hpp"

#include "../common.hpp"
#include "../../internal/image.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

// 候选窗口连通域：band 只做定位，被左右边界切断的组件扩回整页同一连通域。

namespace aiaomr::skeleton::detail::printed {

namespace {

// 单次候选窗口取字形时，被窗口边界切断的组件最多扩回 16 倍面积；超过视为并入邻字/谱线，保留原种子。
constexpr double kRecoverAreaRatio = 16.0;

struct WindowGlyphs {
    int x0{0};
    int y0{0};
    cv::Mat labels;
    cv::Mat stats;
    std::vector<Glyph> glyphs;
};

WindowGlyphs extract_window(const Gray& gray, double cut, int x0, int y0, int x1, int y1,
                            const std::vector<float>& staff_lines) {
    WindowGlyphs window;
    window.x0 = x0;
    window.y0 = y0;
    if (y1 - y0 < 2 || x1 - x0 < 2) {
        return window;
    }
    cv::Mat mask(y1 - y0, x1 - x0, CV_8UC1);
    const int cut_i = static_cast<int>(std::ceil(cut));
    for (int y = 0; y < mask.rows; ++y) {
        const uint8_t* source = gray.row(y0 + y) + static_cast<std::size_t>(x0);
        uchar* target = mask.ptr<uchar>(y);
        for (int x = 0; x < mask.cols; ++x) {
            target[x] = source[x] < cut_i ? 255 : 0;
        }
    }
    {
        const LineInkMask line_mask = line_ink_mask(gray, cut, x0, y0, x1, y1, staff_lines);
        for (int y = 0; y < mask.rows; ++y) {
            uchar* target = mask.ptr<uchar>(y);
            const uint8_t* erased =
                line_mask.erased.data() + static_cast<std::size_t>(y) * line_mask.width;
            for (int x = 0; x < mask.cols; ++x) {
                if (erased[x] != 0) {
                    target[x] = 0;
                }
            }
        }
    }
    cv::Mat centroids;
    const int count =
        cv::connectedComponentsWithStats(mask, window.labels, window.stats, centroids, 8, CV_32S);
    window.glyphs.reserve(static_cast<std::size_t>(std::max(0, count - 1)));
    for (int index = 1; index < count; ++index) {
        const int x = window.stats.at<int>(index, cv::CC_STAT_LEFT);
        const int y = window.stats.at<int>(index, cv::CC_STAT_TOP);
        const int width = window.stats.at<int>(index, cv::CC_STAT_WIDTH);
        const int height = window.stats.at<int>(index, cv::CC_STAT_HEIGHT);
        const int area = window.stats.at<int>(index, cv::CC_STAT_AREA);
        if (width < 1 || height < 2 || area < 2) {
            continue;
        }
        Glyph glyph;
        glyph.rect = common::Rect{x + x0, y + y0, width, height};
        glyph.mask = cv::Mat::zeros(height, width, CV_8UC1);
        glyph.gray = cv::Mat::zeros(height, width, CV_8UC1);
        for (int py = 0; py < height; ++py) {
            for (int px = 0; px < width; ++px) {
                if (window.labels.at<int>(y + py, x + px) == index) {
                    glyph.mask.at<uchar>(py, px) = 255;
                }
                glyph.gray.at<uchar>(py, px) = gray.at(x0 + x + px, y0 + y + py);
            }
        }
        window.glyphs.push_back(std::move(glyph));
    }
    return window;
}

// band 只用于定位：种子组件若贴着窗口边界，按同一页二值/擦线口径扩回完整连通域。
// 完整字形的 bbox 与像素保持不变（原样返回），只有被截断的组件会被替换。
Glyph recover_component(const Gray& gray, double cut, const std::vector<float>& staff_lines,
                        const Glyph& seed) {
    const common::Rect& r = seed.rect;
    const int span = std::max(r.width, r.height);
    const int pad = std::max(8, 2 * span);
    const int x0 = std::max(0, r.x - pad);
    const int y0 = std::max(gray.origin_y, r.y - pad);
    const int x1 = std::min(gray.width, r.x + r.width + pad);
    const int y1 = std::min(gray.storage_bottom(), r.y + r.height + pad);
    const WindowGlyphs window = extract_window(gray, cut, x0, y0, x1, y1, staff_lines);
    if (window.glyphs.empty()) {
        return seed;
    }
    std::vector<int> overlap(static_cast<std::size_t>(window.stats.rows), 0);
    for (int py = 0; py < seed.mask.rows; ++py) {
        for (int px = 0; px < seed.mask.cols; ++px) {
            if (seed.mask.at<uchar>(py, px) == 0) {
                continue;
            }
            const int label = window.labels.at<int>(r.y + py - y0, r.x + px - x0);
            if (label > 0) {
                ++overlap[static_cast<std::size_t>(label)];
            }
        }
    }
    int best = 0;
    for (int label = 1; label < window.stats.rows; ++label) {
        if (overlap[static_cast<std::size_t>(label)] > overlap[static_cast<std::size_t>(best)]) {
            best = label;
        }
    }
    if (best == 0) {
        return seed;
    }
    const int left = window.stats.at<int>(best, cv::CC_STAT_LEFT);
    const int top = window.stats.at<int>(best, cv::CC_STAT_TOP);
    const int width = window.stats.at<int>(best, cv::CC_STAT_WIDTH);
    const int height = window.stats.at<int>(best, cv::CC_STAT_HEIGHT);
    if (left + x0 == r.x && top + y0 == r.y && width == r.width && height == r.height) {
        return seed;
    }
    const int area = window.stats.at<int>(best, cv::CC_STAT_AREA);
    const int seed_area = std::max(1, cv::countNonZero(seed.mask));
    if (static_cast<double>(area) > kRecoverAreaRatio * seed_area || width > 8 * span ||
        height > 8 * span) {
        return seed;
    }
    Glyph glyph;
    glyph.rect = common::Rect{left + x0, top + y0, width, height};
    glyph.mask = cv::Mat::zeros(height, width, CV_8UC1);
    glyph.gray = cv::Mat::zeros(height, width, CV_8UC1);
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            if (window.labels.at<int>(top + py, left + px) == best) {
                glyph.mask.at<uchar>(py, px) = 255;
            }
            glyph.gray.at<uchar>(py, px) = gray.at(left + x0 + px, top + y0 + py);
        }
    }
    return glyph;
}

} // namespace

// 在 [y0,y1) x [x0,x1) 内做墨迹 8 连通域；只清零纯谱线像素（line_ink_mask），保留字形笔画。
// 落在窗口边缘的组件扩回整页同一连通域（band 只做定位；完整字形原样保留）。
std::vector<Glyph> component_glyphs(const Gray& gray, double cut, int y0, int y1, int x0, int x1,
                                    const std::vector<float>& staff_lines) {
    std::vector<Glyph> glyphs;
    // 只扫描本窗口存储的像素（整页=全页；系统条=page_rect 行）；坐标仍为虚拟 page 坐标。
    y0 = std::clamp(y0, gray.origin_y, gray.storage_bottom());
    y1 = std::clamp(y1, gray.origin_y, gray.storage_bottom());
    x0 = std::clamp(x0, 0, gray.width);
    x1 = std::clamp(x1, 0, gray.width);
    if (y1 - y0 < 2 || x1 - x0 < 2) {
        return glyphs;
    }
    WindowGlyphs window = extract_window(gray, cut, x0, y0, x1, y1, staff_lines);
    glyphs.reserve(window.glyphs.size());
    for (Glyph& glyph : window.glyphs) {
        const bool touches_left = glyph.rect.x <= x0 + 1;
        const bool touches_right = glyph.rect.x + glyph.rect.width >= x1 - 1;
        const bool touches_top = glyph.rect.y <= y0 + 1;
        const bool touches_bottom = glyph.rect.y + glyph.rect.height >= y1 - 1;
        // 只恢复被窗口左右边切断的组件（谱表左端小节号/计数跨格）；纵向越界的多为上方歌词/
        // 音符碎片，扩回会把整行文字吸进号带并打乱 token 合并，故保留原样。
        if ((!touches_left && !touches_right) || touches_top || touches_bottom) {
            glyphs.push_back(std::move(glyph));
            continue;
        }
        Glyph recovered = recover_component(gray, cut, staff_lines, glyph);
        if (recovered.rect.y < y0 - 2 || recovered.rect.y + recovered.rect.height > y1 + 2) {
            recovered = std::move(glyph);
        }
        glyphs.push_back(std::move(recovered));
    }
    std::sort(glyphs.begin(), glyphs.end(),
              [](const Glyph& first, const Glyph& second) { return first.rect.x < second.rect.x; });
    return glyphs;
}
} // namespace aiaomr::skeleton::detail::printed
