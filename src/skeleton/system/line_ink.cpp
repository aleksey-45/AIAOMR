#include "common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace aiaomr::skeleton::detail {

namespace {

// 邻线间距内取半窗作为谱线搜索窗；单线时用 1 行抗锯齿邻域（index 邻接，不是判定阈值）。
void line_search_window(const std::vector<float>& lines, std::size_t index, int center,
                        int gray_height, int& hi, int& lo) {
    const int prev = index > 0 ? static_cast<int>(std::lround(lines[index - 1])) : center;
    const int next =
        index + 1 < lines.size() ? static_cast<int>(std::lround(lines[index + 1])) : center;
    const int gap_up = index > 0 ? center - prev : (index + 1 < lines.size() ? next - center : 1);
    const int gap_down = index + 1 < lines.size() ? next - center : (index > 0 ? center - prev : 1);
    const int up = std::max(1, gap_up / 2);
    const int down = std::max(1, gap_down / 2);
    hi = std::clamp(center - up, 0, gray_height - 1);
    lo = std::clamp(center + down, 0, gray_height - 1);
}

// 线中心精修/抗锯齿允许的搜索容差：0.1 个线距（实测 deg17–30 → 2–3 行），不是固定 px。
int line_center_tolerance_rows(const std::vector<float>& lines) {
    if (lines.size() < 2) {
        return 1;
    }
    std::vector<double> gaps;
    gaps.reserve(lines.size() - 1);
    for (std::size_t index = 1; index < lines.size(); ++index) {
        gaps.push_back(static_cast<double>(lines[index]) - static_cast<double>(lines[index - 1]));
    }
    std::sort(gaps.begin(), gaps.end());
    const double gap = gaps[gaps.size() / 2];
    return std::max(1, static_cast<int>(std::lround(gap * 0.1)));
}

// 页面整行灰度中位：若局部窗口内存在一行中位灰度 < cut，说明线本身有 binary 深墨核心；
// V 浅灰线（158>cut）与 Hello 浅线没有深墨核心，只能靠灰度上下沿判线。
bool line_has_dark_core(const Gray& gray, double cut, int x0, int x1,
                        const std::vector<float>& lines, std::size_t index) {
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    const int width = right - left;
    if (width < 2) {
        return false;
    }
    const int center = static_cast<int>(std::lround(lines[index]));
    int hi = 0;
    int lo = 0;
    line_search_window(lines, index, center, gray.height, hi, lo);
    std::vector<int> values(static_cast<std::size_t>(width), 0);
    for (int y = hi; y <= lo; ++y) {
        for (int x = left; x < right; ++x) {
            values[static_cast<std::size_t>(x - left)] = static_cast<int>(gray.at(x, y));
        }
        const std::size_t mid = static_cast<std::size_t>(width / 2);
        std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid),
                         values.end());
        if (values[mid] < cut) {
            return true;
        }
    }
    return false;
}

// 浅灰线回退：binary cut 下不可见的谱线（V 低清线实测中位灰度 158 > cut128）仍按实际灰度
// 对比求上下沿：行中位变暗 + 相对峰暗的像素阈值覆盖；从离中心最近显著行向上下扩展到覆盖
// 相近（0.75–1.3×）的连续行。seed 搜索半径用 0.1deg（线距比例），不是固定 px。
LineInkSpan gray_line_span(const Gray& gray, int x0, int x1, int center,
                           const std::vector<float>& lines, std::size_t index) {
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    const int width = right - left;
    if (width < 2) {
        return {};
    }
    int hi = 0;
    int lo = 0;
    line_search_window(lines, index, center, gray.height, hi, lo);
    if (lo < hi) {
        return {};
    }
    const std::size_t rows = static_cast<std::size_t>(lo - hi + 1);
    std::vector<int> values(static_cast<std::size_t>(width), 0);
    int peak = 0;
    for (int y = hi; y <= lo; ++y) {
        for (int x = left; x < right; ++x) {
            values[static_cast<std::size_t>(x - left)] = static_cast<int>(gray.at(x, y));
        }
        const std::size_t mid = static_cast<std::size_t>(width / 2);
        std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid),
                         values.end());
        peak = std::max(peak, 255 - values[mid]);
    }
    if (peak <= 0) {
        return {};
    }
    const int pixel_cut = 255 - std::max(1, (peak * 2) / 5);
    std::vector<double> coverage(rows, 0.0);
    for (int y = hi; y <= lo; ++y) {
        int dark = 0;
        for (int x = left; x < right; ++x) {
            dark += static_cast<int>(gray.at(x, y)) <= pixel_cut ? 1 : 0;
        }
        coverage[static_cast<std::size_t>(y - hi)] =
            static_cast<double>(dark) / static_cast<double>(width);
    }
    int seed = -1;
    const int tol = line_center_tolerance_rows(lines);
    for (int dist = 0; dist <= tol && seed < 0; ++dist) {
        for (const int sign : {1, -1}) {
            const int y = center + dist * sign;
            if (y >= hi && y <= lo && coverage[static_cast<std::size_t>(y - hi)] >= 0.1) {
                seed = y;
                break;
            }
        }
    }
    if (seed < 0) {
        return {};
    }
    const double seed_cov = coverage[static_cast<std::size_t>(seed - hi)];
    const auto extendable = [&](int y) {
        const double cov = coverage[static_cast<std::size_t>(y - hi)];
        return cov >= seed_cov * 0.75 && cov <= seed_cov * 1.3;
    };
    int top = seed;
    while (top - 1 >= hi && extendable(top - 1)) {
        --top;
    }
    int bottom = seed;
    while (bottom + 1 <= lo && extendable(bottom + 1)) {
        ++bottom;
    }
    return LineInkSpan{top, bottom};
}

} // namespace

std::vector<LineInkSpan> line_ink_spans(const Gray& gray, double cut, int x0, int x1,
                                        const std::vector<float>& lines) {
    std::vector<LineInkSpan> spans(lines.size());
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    const int width = right - left;
    if (lines.empty() || width < 2 || gray.empty()) {
        return spans;
    }
    // 真实谱线行的判据：行实际墨迹总量（gray<cut 的像素数）占峰值的 ≥50%，且触带边或覆盖
    // ≥80% 带宽（宽带里被 TAB 数字打断的线仍算整行；glyph 横笔/符头边在窄 ROI 内不触边且
    // 覆盖不足）。线中心只限定邻线间搜索窗；不再用固定 ±pad、erase_wide_rows 或最长单 run。
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const int center = static_cast<int>(std::lround(lines[index]));
        int hi = 0;
        int lo = 0;
        line_search_window(lines, index, center, gray.height, hi, lo);
        if (lo < hi) {
            continue;
        }
        const int rows = lo - hi + 1;
        std::vector<int> total(static_cast<std::size_t>(rows), 0);
        std::vector<uint8_t> edge(static_cast<std::size_t>(rows), 0);
        int peak = 0;
        for (int y = hi; y <= lo; ++y) {
            int count = 0;
            int first = -1;
            int last = -1;
            for (int x = left; x < right; ++x) {
                if (gray.at(x, y) < cut) {
                    if (first < 0) {
                        first = x;
                    }
                    last = x;
                    ++count;
                }
            }
            total[static_cast<std::size_t>(y - hi)] = count;
            edge[static_cast<std::size_t>(y - hi)] = (first == left || last == right - 1) ? 1 : 0;
            peak = std::max(peak, count);
        }
        if (peak <= 0) {
            continue;
        }
        int top = -1;
        int bottom = -1;
        for (int y = hi; y <= lo; ++y) {
            const int count = total[static_cast<std::size_t>(y - hi)];
            if (count <= 0 || count * 2 < peak) {
                continue;
            }
            if (edge[static_cast<std::size_t>(y - hi)] == 0 && count * 10 < width * 8) {
                continue;
            }
            top = top < 0 ? y : top;
            bottom = y;
        }
        if (top >= 0) {
            spans[index] = LineInkSpan{top, bottom};
        }
    }
    bool all_valid = true;
    bool any_light_line = false;
    bool any_dark_halo = false;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        all_valid = all_valid && spans[index].valid();
        any_light_line =
            any_light_line || !line_has_dark_core(gray, cut, left, right, lines, index);
        if (spans[index].valid()) {
            const int above = spans[index].top - 1;
            const int below = spans[index].bottom + 1;
            int above_dark = 0;
            int below_dark = 0;
            for (int x = left; x < right; ++x) {
                above_dark += above >= 0 && gray.at(x, above) < cut ? 1 : 0;
                below_dark += below < gray.height && gray.at(x, below) < cut ? 1 : 0;
            }
            if (above_dark * 10 >= width || below_dark * 10 >= width) {
                any_dark_halo = true;
            }
        }
    }
    // 只要有线在**本带内**没有深墨核心、binary 不可见，或 binary 上下沿之外仍有≥10%带宽的
    // 深墨抗锯齿边（说明 binary 只抓到核心行、漏掉真实灰度 halo），整组改用实际灰度局部
    // 上下沿。深线单行使仍用 binary 实际墨迹；无固定线距 px 分界。
    if (!all_valid || any_light_line || any_dark_halo) {
        for (std::size_t index = 0; index < lines.size(); ++index) {
            spans[index] = gray_line_span(
                gray, left, right, static_cast<int>(std::lround(lines[index])), lines, index);
        }
    }
    return spans;
}

LineInkMask line_ink_mask(const Gray& gray, double cut, int x0, int y0, int x1, int y1,
                          const std::vector<float>& lines) {
    LineInkMask mask;
    if (gray.empty() || lines.empty()) {
        return mask;
    }
    const int left = std::clamp(x0, 0, gray.width);
    const int top = std::clamp(y0, 0, gray.height);
    const int right = std::clamp(x1, 0, gray.width);
    const int bottom = std::clamp(y1, 0, gray.height);
    if (right <= left || bottom <= top) {
        return mask;
    }
    mask.origin_x = left;
    mask.origin_y = top;
    mask.width = right - left;
    mask.height = bottom - top;
    mask.erased.assign(static_cast<std::size_t>(mask.width) * mask.height, 0);
    mask.spans = line_ink_spans(gray, cut, left, right, lines);
    const int width = mask.width;
    std::vector<int> counts(static_cast<std::size_t>(width), 0);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        LineInkSpan span = mask.spans[index];
        if (!span.valid() || !line_has_dark_core(gray, cut, left, right, lines, index)) {
            continue; // 浅灰线在 binary 中无线墨可擦；擦掉深色像素只会伤字形
        }
        // 实际线带横向覆盖≥80%带宽的相邻深墨行也属于线带（截断/抗锯齿边）；把它们并入
        // 几何范围，避免“线外一行深墨”被误当字形越界而整列不擦。字形行覆盖稀疏，不并入。
        int hi = 0;
        int lo = 0;
        line_search_window(lines, index, static_cast<int>(std::lround(lines[index])), gray.height,
                           hi, lo);
        const auto row_covers = [&](int y) {
            int dark = 0;
            for (int x = left; x < right; ++x) {
                dark += static_cast<int>(gray.at(x, y)) < cut ? 1 : 0;
            }
            return dark * 10 >= width * 8;
        };
        while (span.top - 1 >= hi && row_covers(span.top - 1)) {
            --span.top;
        }
        while (span.bottom + 1 <= lo && row_covers(span.bottom + 1)) {
            ++span.bottom;
        }
        mask.spans[index] = span;
        for (int x = left; x < right; ++x) {
            int count = 0;
            for (int y = span.top; y <= span.bottom; ++y) {
                count += static_cast<int>(gray.at(x, y)) < cut ? 1 : 0;
            }
            counts[static_cast<std::size_t>(x - left)] = count;
        }
        std::vector<int> positive;
        positive.reserve(static_cast<std::size_t>(width));
        for (const int count : counts) {
            if (count > 0) {
                positive.push_back(count);
            }
        }
        if (positive.empty()) {
            continue;
        }
        // 线本身的 binary 厚度从本带逐列正 thickness 的中位实测得到（纯线列占多数，
        // 字形叠加只会变厚；下四分位会在抗锯齿让纯线厚 1–2 行间跳动时低估而漏擦）；
        // 不写死行数。字形叠加/越出线带的整列保留。
        const std::size_t median = positive.size() / 2;
        std::nth_element(positive.begin(), positive.begin() + static_cast<std::ptrdiff_t>(median),
                         positive.end());
        const int line_thickness = positive[median];
        if (left <= 140 && 140 < right) {
            for (int yy = span.top - 1; yy <= span.bottom + 1; ++yy) {
            }
        }
        for (int x = left; x < right; ++x) {
            const int count = counts[static_cast<std::size_t>(x - left)];
            if (count <= 0) {
                continue;
            }
            const bool extends_outside =
                (span.top - 1 >= 0 && gray.at(x, span.top - 1) < cut) ||
                (span.bottom + 1 < gray.height && gray.at(x, span.bottom + 1) < cut);
            if (extends_outside || count > line_thickness) {
                continue; // 字形竖/斜笔/叠加横笔：整列保留
            }
            for (int y = span.top; y <= span.bottom; ++y) {
                if (y < top || y >= bottom || gray.at(x, y) >= cut) {
                    continue;
                }
                mask.erased[static_cast<std::size_t>(y - top) * width +
                            static_cast<std::size_t>(x - left)] = 1;
            }
        }
    }
    return mask;
}

InkBand ink_band(const Gray& gray, double cut, int x0, int y0, int x1, int y1,
                 const std::vector<float>& erase_rows) {
    InkBand band;
    if (gray.empty()) {
        return band;
    }
    const int left = std::clamp(x0, 0, gray.width);
    const int top = std::clamp(y0, 0, gray.height);
    const int right = std::clamp(x1, 0, gray.width);
    const int bottom = std::clamp(y1, 0, gray.height);
    if (right <= left || bottom <= top) {
        return band;
    }
    band.origin_x = left;
    band.origin_y = top;
    band.width = right - left;
    band.height = bottom - top;
    band.bits.resize(static_cast<std::size_t>(band.width) * band.height);
    for (int row = 0; row < band.height; ++row) {
        for (int column = 0; column < band.width; ++column) {
            band.bits[static_cast<std::size_t>(row) * band.width + column] =
                gray.at(left + column, top + row) < cut ? 1 : 0;
        }
    }
    if (!erase_rows.empty()) {
        const LineInkMask line_mask =
            line_ink_mask(gray, cut, left, top, right, bottom, erase_rows);
        band.erased = line_mask.erased;
        band.line_spans = line_mask.spans;
        for (std::size_t p = 0; p < band.bits.size(); ++p) {
            if (band.erased[p] != 0) {
                band.bits[p] = 0;
            }
        }
    }
    return band;
}

std::vector<uint8_t> line_geometry_rows(int height, const std::vector<float>& lines,
                                        const std::vector<LineInkSpan>& spans) {
    std::vector<uint8_t> rows(static_cast<std::size_t>(std::max(0, height)), 0);
    if (height <= 0) {
        return rows;
    }
    for (const LineInkSpan& span : spans) {
        if (!span.valid()) {
            continue;
        }
        for (int y = std::max(0, span.top); y <= std::min(height - 1, span.bottom); ++y) {
            rows[static_cast<std::size_t>(y)] = 1;
        }
    }
    const int tolerance = lines.empty() ? 1 : line_center_tolerance_rows(lines);
    for (const float line : lines) {
        const int center = static_cast<int>(std::lround(line));
        for (int y = center - tolerance; y <= center + tolerance; ++y) {
            if (y >= 0 && y < height) {
                rows[static_cast<std::size_t>(y)] = 1;
            }
        }
    }
    return rows;
}

} // namespace aiaomr::skeleton::detail
