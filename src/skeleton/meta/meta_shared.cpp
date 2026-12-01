#include "../internal/image.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "meta_internal.hpp"
#include "../system/marks_common.hpp"

namespace aiaomr::skeleton::detail {

// header 字形搜索窗宽：header_window_deg 与「页剩余宽度 × header_region_ratio」取小，
// 防止窄系统把正文内容并进 header 搜索窗（默认 0.45 在现行页面尺度上不触发）。
int header_window_px(const Gray& gray, int x_left, double deg,
                     const SkeletonThresholds& thresholds) {
    const double by_deg = thresholds.header.window_deg * deg;
    const double by_region =
        thresholds.header.region_ratio * static_cast<double>(std::max(0, gray.width - x_left));
    return std::max(0, static_cast<int>(std::lround(std::min(by_deg, by_region))));
}


int staff_left_edge(const Gray& gray, double cut, const std::vector<float>& staff_lines,
                    int min_run_px) {
    if (staff_lines.empty()) {
        return 0;
    }
    const int row = std::clamp(static_cast<int>(std::lround(staff_lines.front())), 0,
                               gray.height - 1);
    // 谱线行上找“第一条长横线”的起点：页面边框/括号/谱号都是短 run，
    // 只认连续（允许 ≤2px 断口）≥ min_run_px 的横线，避免把 x=0 的页面边框当谱线起点。
    int run_start = -1;
    int run_len = 0;
    int gap = 0;
    for (int x = 0; x < gray.width; ++x) {
        bool dark = false;
        for (int delta = -1; delta <= 1 && !dark; ++delta) {
            const int y = std::clamp(row + delta, 0, gray.height - 1);
            dark = static_cast<double>(gray.at(x, y)) < cut;
        }
        if (dark) {
            if (run_start < 0) {
                run_start = x;
            }
            ++run_len;
            gap = 0;
            continue;
        }
        if (run_start < 0) {
            continue;
        }
        if (++gap <= 2) {
            continue;
        }
        if (run_len >= min_run_px) {
            return run_start;
        }
        run_start = -1;
        run_len = 0;
        gap = 0;
    }
    if (run_start >= 0 && run_len >= min_run_px) {
        return run_start;
    }
    return 0;
}

// 旧 headers.py::find_header_x1 的墨块并串法：从系统左边线开始，块间水平间隙
// <= thresholds.header.join_gap_deg 就并进 header 字形串，返回串右缘 + pad。作为角色法的兜底。
int fallback_header_right(const Gray& gray, double cut, int x_left, double staff_top,
                          double staff_bottom, double deg,
                          const std::vector<float>& staff_lines,
                          const SkeletonThresholds& thresholds, bool loose_start,
                          double band_pad_deg, double window_deg) {
    if (deg <= 0.0) {
        return -1;
    }
    const int y0 = static_cast<int>(std::lround(staff_top - band_pad_deg * deg));
    const int y1 = static_cast<int>(std::lround(staff_bottom + band_pad_deg * deg)) + 1;
    const int x1 =
        std::min(gray.width, x_left + static_cast<int>(std::lround(window_deg * deg)));
    const InkBand band = ink_band(gray, cut, x_left, y0, x1, y1, staff_lines,
                                  common::kLineRowPadPx, true);
    if (band.empty()) {
        return -1;
    }
    const double min_area =
        thresholds.header.block_min_area_deg2 * deg * deg;
    std::vector<GlyphComponent> blocks;
    for (const GlyphComponent& component : glyph_components(band)) {
        if (static_cast<double>(component.area) < min_area) {
            continue;
        }
        // 被搜索窗右缘截断的块右缘不可信：它是窗口后的内容字形，不算 header 串。
        if (component.x + component.width >= band.width - 1) {
            continue;
        }
        blocks.push_back(component);
    }
    if (blocks.empty()) {
        return -1;
    }
    std::sort(blocks.begin(), blocks.end(),
              [](const GlyphComponent& a, const GlyphComponent& b) { return a.x < b.x; });
    const double start_gap = thresholds.header.start_gap_deg * deg;
    const GlyphComponent* start = nullptr;
    for (const GlyphComponent& block : blocks) {
        if (static_cast<double>(block.x) <= start_gap) {
            start = &block;
            break;
        }
    }
    if (start == nullptr) {
        // V 视频帧的左侧可能被 UI 水印/遮罩挡住，导致 x_left 附近没有墨迹块：
        // 宽松模式直接以第一个墨迹块作为 header 串起点（随后 crop 会按空白列吸附，不会切内容）。
        if (loose_start && !blocks.empty()) {
            start = &blocks.front();
        } else {
            return -1;
        }
    }
    const double join_gap = thresholds.header.join_gap_deg * deg;
    int right = start->x + start->width;
    for (const GlyphComponent& block : blocks) {
        if (block.x <= right) {
            right = std::max(right, block.x + block.width);
            continue;
        }
        if (static_cast<double>(block.x - right) <= join_gap) {
            right = std::max(right, block.x + block.width);
            continue;
        }
        break;
    }
    return x_left + right +
           static_cast<int>(std::lround(thresholds.header.end_pad_deg * deg));
}

std::vector<HeaderItem> header_items(const InkBand& band, int staff_middle_y, double deg) {
    std::vector<HeaderItem> items;
    const int middle = staff_middle_y - band.origin_y;
    for (const ColumnRun& run : column_runs(band, 2)) {
        HeaderItem item;
        item.run = run;
        item.abs_x0 = band.origin_x + run.x0;
        item.abs_x1 = band.origin_x + run.x1;
        bool above = false;
        bool below = false;
        for (int row = 0; row < band.height; ++row) {
            bool any = false;
            for (int column = run.x0; column <= run.x1; ++column) {
                if (band.at(column, row) != 0) {
                    any = true;
                    break;
                }
            }
            if (!any) {
                continue;
            }
            if (row < middle) {
                above = true;
            } else if (row > middle) {
                below = true;
            }
        }
        item.split = above && below;
        (void)deg;
        items.push_back(item);
    }
    std::sort(items.begin(), items.end(),
              [](const HeaderItem& a, const HeaderItem& b) { return a.abs_x0 < b.abs_x0; });
    return items;
}

// 在谱带里截一块子矩形、去空白边后归一化成 16x24 画布；空区域返回 nullopt。
std::optional<GlyphCanvas> digit_canvas(const InkBand& band, int x0, int x1, int y0, int y1) {
    const int left = std::clamp(x0, 0, band.width);
    const int right = std::clamp(x1, 0, band.width);
    const int top = std::clamp(y0, 0, band.height);
    const int bottom = std::clamp(y1, 0, band.height);
    if (right <= left || bottom <= top) {
        return std::nullopt;
    }
    int ink_left = right;
    int ink_right = left;
    int ink_top = bottom;
    int ink_bottom = top;
    for (int row = top; row < bottom; ++row) {
        for (int column = left; column < right; ++column) {
            if (band.at(column, row) == 0) {
                continue;
            }
            ink_left = std::min(ink_left, column);
            ink_right = std::max(ink_right, column);
            ink_top = std::min(ink_top, row);
            ink_bottom = std::max(ink_bottom, row);
        }
    }
    if (ink_right < ink_left || ink_bottom < ink_top) {
        return std::nullopt;
    }
    const int width = ink_right - ink_left + 1;
    const int height = ink_bottom - ink_top + 1;
    std::vector<uint8_t> bits;
    bits.reserve(static_cast<std::size_t>(width) * height);
    for (int row = ink_top; row <= ink_bottom; ++row) {
        for (int column = ink_left; column <= ink_right; ++column) {
            bits.push_back(band.at(column, row));
        }
    }
    return normalize_mask(bits, width, height);
}

}  // namespace aiaomr::skeleton::detail
