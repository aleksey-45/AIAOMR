#include "common.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

// 行中位（k 阶统计量 width/2），与 nth_element 同值。纸底长 run 会让 ++hist[row[x]] 形成
// store-forwarding 依赖链；宽行（>=512）用 4 路交错直方图打破依赖后合并，结果逐位相同。
// 快速路径：最大值出现次数使「小于它的像素数 <= mid」时中位必为最大值（纸底/实心线行）。
int row_median_histogram(const uint8_t* row, int width, std::array<uint32_t, 256>& histogram) {
    const std::size_t mid = static_cast<std::size_t>(width / 2);
    uint8_t maximum = 0;
    for (int x = 0; x < width; ++x)
        maximum = row[x] > maximum ? row[x] : maximum;
    int max_count = 0;
    for (int x = 0; x < width; ++x)
        max_count += row[x] == maximum ? 1 : 0;
    if (static_cast<std::size_t>(width - max_count) <= mid)
        return static_cast<int>(maximum);
    if (width >= 512) {
        std::array<uint32_t, 256> h0{}, h1{}, h2{}, h3{};
        int x = 0;
        for (; x + 3 < width; x += 4) {
            ++h0[row[x]];
            ++h1[row[x + 1]];
            ++h2[row[x + 2]];
            ++h3[row[x + 3]];
        }
        for (; x < width; ++x)
            ++h0[row[x]];
        for (std::size_t value = 0; value < 256; ++value)
            histogram[value] = h0[value] + h1[value] + h2[value] + h3[value];
    } else {
        histogram.fill(0);
        for (int x = 0; x < width; ++x)
            ++histogram[row[x]];
    }
    std::size_t accumulated = 0;
    for (std::size_t value = 0; value < 256; ++value) {
        accumulated += histogram[value];
        if (accumulated > mid)
            return static_cast<int>(value);
    }
    return 255;
}

// 行 y 在 [left,right) 内的暗像素占比是否 ≥80%（线带几何扩展判据）。
bool row_covers_wide(const Gray& gray, int left, int right, int y, int cut_i) {
    const int width = right - left;
    const uint8_t* row = gray.pixels.data() + static_cast<std::size_t>(y) * gray.width +
                         static_cast<std::size_t>(left);
    int dark = 0;
    for (int x = 0; x < width; ++x) {
        dark += row[x] < cut_i ? 1 : 0;
    }
    return dark * 10 >= width * 8;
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
    std::array<uint32_t, 256> histogram{};
    int peak = 0;
    for (int y = hi; y <= lo; ++y) {
        const uint8_t* row = gray.pixels.data() + static_cast<std::size_t>(y) * gray.width +
                             static_cast<std::size_t>(left);
        peak = std::max(peak, 255 - row_median_histogram(row, width, histogram));
    }
    if (peak <= 0) {
        return {};
    }
    const int pixel_cut = 255 - std::max(1, (peak * 2) / 5);
    std::vector<double> coverage(rows, 0.0);
    for (int y = hi; y <= lo; ++y) {
        int dark = 0;
        const uint8_t* row = gray.pixels.data() + static_cast<std::size_t>(y) * gray.width +
                             static_cast<std::size_t>(left);
        for (int x = 0; x < width; ++x) {
            dark += row[x] <= pixel_cut ? 1 : 0;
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

namespace {

// 线墨分析：线带实际上下沿 + 每线“是否有深墨核心”。行中位灰度 < cut 当且仅当该行 gray<cut
// 的像素数 > 宽/2；span 首遍扫描已逐行统计该计数，直接复用，不再逐行 nth_element 求中位。
// 深墨核心含义：本带内存在 binary 可见的线芯行（V 浅灰线/Hello 浅线没有，只能走灰度上下沿）。
struct LineInkAnalysis {
    std::vector<LineInkSpan> spans;
    std::vector<uint8_t> dark_core;
};

LineInkAnalysis analyze_line_ink(const Gray& gray, double cut, int left, int right,
                                 const std::vector<float>& lines) {
    LineInkAnalysis out;
    out.spans.assign(lines.size(), LineInkSpan{});
    out.dark_core.assign(lines.size(), 0);
    const int width = right - left;
    if (lines.empty() || width < 2 || gray.empty()) {
        return out;
    }
    const int cut_i = static_cast<int>(std::ceil(cut));
    const uint8_t* pixels = gray.pixels.data();
    const int page_width = gray.width;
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
        bool dark_core = false;
        for (int y = hi; y <= lo; ++y) {
            const uint8_t* row =
                pixels + static_cast<std::size_t>(y) * page_width + static_cast<std::size_t>(left);
            int count = 0;
            for (int x = 0; x < width; ++x) {
                count += row[x] < cut_i ? 1 : 0;
            }
            int first = -1;
            int last = -1;
            if (count > 0) {
                for (first = 0; row[first] >= cut_i; ++first) {
                }
                for (last = width - 1; row[last] >= cut_i; --last) {
                }
            }
            total[static_cast<std::size_t>(y - hi)] = count;
            edge[static_cast<std::size_t>(y - hi)] = (first == 0 || last == width - 1) ? 1 : 0;
            peak = std::max(peak, count);
            dark_core = dark_core || count > width / 2;
        }
        out.dark_core[index] = dark_core ? 1 : 0;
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
            out.spans[index] = LineInkSpan{top, bottom};
        }
    }
    bool all_valid = true;
    bool any_light_line = false;
    bool any_dark_halo = false;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        all_valid = all_valid && out.spans[index].valid();
        any_light_line = any_light_line || out.dark_core[index] == 0;
        if (out.spans[index].valid()) {
            const int above = out.spans[index].top - 1;
            const int below = out.spans[index].bottom + 1;
            const uint8_t* above_row = above >= 0
                                           ? pixels + static_cast<std::size_t>(above) * page_width +
                                                 static_cast<std::size_t>(left)
                                           : nullptr;
            const uint8_t* below_row = below < gray.height
                                           ? pixels + static_cast<std::size_t>(below) * page_width +
                                                 static_cast<std::size_t>(left)
                                           : nullptr;
            int above_dark = 0;
            int below_dark = 0;
            for (int x = 0; x < width; ++x) {
                above_dark += above_row != nullptr && above_row[x] < cut_i ? 1 : 0;
                below_dark += below_row != nullptr && below_row[x] < cut_i ? 1 : 0;
            }
            if (above_dark * 10 >= width || below_dark * 10 >= width)
                any_dark_halo = true;
        }
    }
    // 只要有线在**本带内**没有深墨核心、binary 不可见，或 binary 上下沿之外仍有≥10%带宽的
    // 深墨抗锯齿边（说明 binary 只抓到核心行、漏掉真实灰度 halo），整组改用实际灰度局部
    // 上下沿。深线单行使仍用 binary 实际墨迹；无固定线距 px 分界。
    if (!all_valid || any_light_line || any_dark_halo) {
        for (std::size_t index = 0; index < lines.size(); ++index) {
            out.spans[index] = gray_line_span(
                gray, left, right, static_cast<int>(std::lround(lines[index])), lines, index);
        }
    }
    return out;
}

} // namespace

std::vector<LineInkSpan> line_ink_spans(const Gray& gray, double cut, int x0, int x1,
                                        const std::vector<float>& lines) {
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    return analyze_line_ink(gray, cut, left, right, lines).spans;
}

std::vector<LineInkSpan> line_ink_geometry_spans(const Gray& gray, double cut, int x0, int x1,
                                                 const std::vector<float>& lines) {
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    const int width = right - left;
    LineInkAnalysis analysis = analyze_line_ink(gray, cut, left, right, lines);
    if (width < 2 || gray.empty()) {
        return analysis.spans;
    }
    // 与 line_ink_mask().spans 同口径：实际线带上下沿 + 横向覆盖 ≥80% 带宽的相邻深墨行。
    // 只取几何 spans 的消费者（切线/空白列/TAB 谱号/soft 模板）不必构建逐像素 erased mask。
    const int cut_i = static_cast<int>(std::ceil(cut));
    for (std::size_t index = 0; index < lines.size(); ++index) {
        LineInkSpan span = analysis.spans[index];
        if (!span.valid() || analysis.dark_core[index] == 0) {
            continue;
        }
        int hi = 0;
        int lo = 0;
        line_search_window(lines, index, static_cast<int>(std::lround(lines[index])), gray.height,
                           hi, lo);
        while (span.top - 1 >= hi && row_covers_wide(gray, left, right, span.top - 1, cut_i))
            --span.top;
        while (span.bottom + 1 <= lo && row_covers_wide(gray, left, right, span.bottom + 1, cut_i))
            ++span.bottom;
        analysis.spans[index] = span;
    }
    return analysis.spans;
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
    const int width = mask.width;
    LineInkAnalysis analysis = analyze_line_ink(gray, cut, left, right, lines);
    const int cut_i = static_cast<int>(std::ceil(cut));
    const uint8_t* pixels = gray.pixels.data();
    const int page_width = gray.width;
    std::vector<int> counts(static_cast<std::size_t>(width), 0);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        LineInkSpan span = analysis.spans[index];
        if (!span.valid() || analysis.dark_core[index] == 0) {
            continue; // 浅灰线在 binary 中无线墨可擦；擦掉深色像素只会伤字形
        }
        // 实际线带横向覆盖≥80%带宽的相邻深墨行也属于线带（截断/抗锯齿边）；把它们并入
        // 几何范围，避免“线外一行深墨”被误当字形越界而整列不擦。字形行覆盖稀疏，不并入。
        int hi = 0;
        int lo = 0;
        line_search_window(lines, index, static_cast<int>(std::lround(lines[index])), gray.height,
                           hi, lo);
        while (span.top - 1 >= hi && row_covers_wide(gray, left, right, span.top - 1, cut_i))
            --span.top;
        while (span.bottom + 1 <= lo && row_covers_wide(gray, left, right, span.bottom + 1, cut_i))
            ++span.bottom;
        analysis.spans[index] = span;
        // 行主序累加每列线墨像素数（与按列计数和相同，缓存更友好）。
        std::fill(counts.begin(), counts.end(), 0);
        for (int y = span.top; y <= span.bottom; ++y) {
            const uint8_t* row =
                pixels + static_cast<std::size_t>(y) * page_width + static_cast<std::size_t>(left);
            for (int x = 0; x < width; ++x)
                counts[static_cast<std::size_t>(x)] += row[x] < cut_i ? 1 : 0;
        }
        std::vector<int> positive;
        positive.reserve(static_cast<std::size_t>(width));
        for (const int count : counts) {
            if (count > 0)
                positive.push_back(count);
        }
        if (positive.empty())
            continue;
        // 线本身的 binary 厚度从本带逐列正 thickness 的中位实测得到（纯线列占多数，
        // 字形叠加只会变厚；下四分位会在抗锯齿让纯线厚 1–2 行间跳动时低估而漏擦）；
        // 不写死行数。字形叠加/越出线带的整列保留。
        const std::size_t median = positive.size() / 2;
        std::nth_element(positive.begin(), positive.begin() + static_cast<std::ptrdiff_t>(median),
                         positive.end());
        const int line_thickness = positive[median];
        const uint8_t* above_row =
            span.top - 1 >= 0 ? pixels + static_cast<std::size_t>(span.top - 1) * page_width
                              : nullptr;
        const uint8_t* below_row =
            span.bottom + 1 < gray.height
                ? pixels + static_cast<std::size_t>(span.bottom + 1) * page_width
                : nullptr;
        for (int x = left; x < right; ++x) {
            const int local = x - left;
            const int count = counts[static_cast<std::size_t>(local)];
            if (count <= 0)
                continue;
            const bool extends_outside = (above_row != nullptr && above_row[x] < cut_i) ||
                                         (below_row != nullptr && below_row[x] < cut_i);
            if (extends_outside || count > line_thickness)
                continue; // 字形竖/斜笔/叠加横笔：整列保留
            for (int y = span.top; y <= span.bottom; ++y) {
                if (y < top || y >= bottom)
                    continue;
                if (pixels[static_cast<std::size_t>(y) * page_width + x] >= cut_i)
                    continue;
                mask.erased[static_cast<std::size_t>(y - top) * width +
                            static_cast<std::size_t>(local)] = 1;
            }
        }
    }
    mask.spans = std::move(analysis.spans);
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
    const int cut_i = static_cast<int>(std::ceil(cut));
    const uint8_t* pixels = gray.pixels.data();
    for (int row = 0; row < band.height; ++row) {
        const uint8_t* source = pixels + static_cast<std::size_t>(top + row) * gray.width +
                                static_cast<std::size_t>(left);
        uint8_t* target = band.bits.data() + static_cast<std::size_t>(row) * band.width;
        for (int column = 0; column < band.width; ++column) {
            target[column] = source[column] < cut_i ? 1 : 0;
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
        band.line_rows.assign(static_cast<std::size_t>(band.height), 0);
        for (const LineInkSpan& span : band.line_spans) {
            if (!span.valid()) {
                continue;
            }
            const int from = std::max(span.top, band.origin_y);
            const int to = std::min(span.bottom, band.origin_y + band.height - 1);
            for (int y = from; y <= to; ++y) {
                band.line_rows[static_cast<std::size_t>(y - band.origin_y)] = 1;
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
