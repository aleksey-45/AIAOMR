#include "common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

// S3 谱带证据提取与几何辅助：墨迹掩码（抹谱线）、连通域、列 run、竖笔/调号笔画，
// 以及谱表上方文字带的字形筛选/token 切分/格框定位。数字模板在 marks_templates.cpp。

namespace aiaomr::skeleton::detail {

namespace {

// 浅灰线回退：binary cut 下不可见的谱线（V 低清线实测中位灰度 158 > cut128）仍按实际灰度
// 对比求上下沿：行中位变暗 + 相对峰暗的像素阈值覆盖；从离中心最近显著行向上下扩展到覆盖
// 相近（0.75–1.3×）的连续行。需用整页 x 范围，窄 header 带内的字形密度会把中位噪声抬高。
LineInkSpan gray_line_span(const Gray& gray, int x0, int x1, int center,
                           const std::vector<float>& lines, std::size_t index) {
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    const int width = right - left;
    if (width < 2) {
        return {};
    }
    const int prev = index > 0 ? static_cast<int>(std::lround(lines[index - 1])) : center;
    const int next =
        index + 1 < lines.size() ? static_cast<int>(std::lround(lines[index + 1])) : center;
    const int gap_up = index > 0 ? center - prev : (index + 1 < lines.size() ? next - center : 4);
    const int gap_down = index + 1 < lines.size() ? next - center : (index > 0 ? center - prev : 4);
    const int hi = std::clamp(center - std::max(2, gap_up / 2), 0, gray.height - 1);
    const int lo = std::clamp(center + std::max(2, gap_down / 2), 0, gray.height - 1);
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
    for (const int delta : {0, -1, 1, -2, 2}) {
        const int y = center + delta;
        if (y >= hi && y <= lo && coverage[static_cast<std::size_t>(y - hi)] >= 0.1) {
            seed = y;
            break;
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
        const int prev = index > 0 ? static_cast<int>(std::lround(lines[index - 1])) : center;
        const int next =
            index + 1 < lines.size() ? static_cast<int>(std::lround(lines[index + 1])) : center;
        const int gap_up =
            index > 0 ? center - prev : (index + 1 < lines.size() ? next - center : 4);
        const int gap_down =
            index + 1 < lines.size() ? next - center : (index > 0 ? center - prev : 4);
        const int hi = std::clamp(center - std::max(2, gap_up / 2), 0, gray.height - 1);
        const int lo = std::clamp(center + std::max(2, gap_down / 2), 0, gray.height - 1);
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
    for (const LineInkSpan& span : spans) {
        all_valid = all_valid && span.valid();
    }
    double gap_sum = 0.0;
    for (std::size_t index = 1; index < lines.size(); ++index) {
        gap_sum += static_cast<double>(lines[index] - lines[index - 1]);
    }
    const double mean_gap =
        lines.size() > 1 ? gap_sum / static_cast<double>(lines.size() - 1) : 0.0;
    // 低线距（<20px，V 低清 17–19）的灰度抗锯齿 halo 跨多行且常 >cut（实测 V 浅线 158），
    // binary 覆盖会漏掉真实上下沿；或 binary 下已有线不可见时，整组改用实际灰度局部上下沿。
    // P/A4 页 deg>=20、深线核心 1px 时 binary 实际墨迹更稳。
    if (!all_valid || (mean_gap > 0.0 && mean_gap < 20.0)) {
        for (std::size_t index = 0; index < lines.size(); ++index) {
            spans[index] = gray_line_span(
                gray, left, right, static_cast<int>(std::lround(lines[index])), lines, index);
        }
    }
    return spans;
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
        const std::vector<LineInkSpan> spans = line_ink_spans(gray, cut, left, right, erase_rows);
        std::vector<uint8_t> erased(static_cast<std::size_t>(band.height), 0);
        for (const LineInkSpan& span : spans) {
            if (!span.valid()) {
                continue;
            }
            for (int y = span.top; y <= span.bottom; ++y) {
                if (y < top || y >= bottom) {
                    continue;
                }
                const int row = y - top;
                if (erased[static_cast<std::size_t>(row)] != 0) {
                    continue;
                }
                erased[static_cast<std::size_t>(row)] = 1;
                std::fill(band.bits.begin() + static_cast<std::size_t>(row) * band.width,
                          band.bits.begin() + static_cast<std::size_t>(row + 1) * band.width,
                          static_cast<uint8_t>(0));
            }
        }
        for (int row = 0; row < band.height; ++row) {
            if (erased[static_cast<std::size_t>(row)] != 0) {
                band.erased_rows.push_back(row);
            }
        }
    }
    return band;
}

std::vector<GlyphComponent> glyph_components(const InkBand& band) {
    std::vector<GlyphComponent> components;
    if (band.empty()) {
        return components;
    }
    cv::Mat mask(band.height, band.width, CV_8UC1);
    for (int row = 0; row < band.height; ++row) {
        for (int column = 0; column < band.width; ++column) {
            mask.at<uchar>(row, column) = band.at(column, row) != 0 ? 1 : 0;
        }
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8, CV_32S);
    components.reserve(static_cast<std::size_t>(std::max(0, count - 1)));
    for (int index = 1; index < count; ++index) {
        GlyphComponent component;
        component.x = stats.at<int>(index, cv::CC_STAT_LEFT);
        component.y = stats.at<int>(index, cv::CC_STAT_TOP);
        component.width = stats.at<int>(index, cv::CC_STAT_WIDTH);
        component.height = stats.at<int>(index, cv::CC_STAT_HEIGHT);
        component.area = stats.at<int>(index, cv::CC_STAT_AREA);
        components.push_back(component);
    }
    return components;
}

std::vector<ColumnRun> column_runs(const InkBand& band, int min_width) {
    std::vector<ColumnRun> runs;
    if (band.empty()) {
        return runs;
    }
    std::vector<int> ink_columns;
    ink_columns.reserve(static_cast<std::size_t>(band.width));
    for (int column = 0; column < band.width; ++column) {
        for (int row = 0; row < band.height; ++row) {
            if (band.at(column, row) != 0) {
                ink_columns.push_back(column);
                break;
            }
        }
    }
    std::size_t index = 0;
    while (index < ink_columns.size()) {
        const int start = ink_columns[index];
        int end = start;
        while (index + 1 < ink_columns.size() && ink_columns[index + 1] == end + 1) {
            ++index;
            end = ink_columns[index];
        }
        ++index;
        if (end - start + 1 < std::max(1, min_width)) {
            continue;
        }
        ColumnRun run;
        run.x0 = start;
        run.x1 = end;
        run.top = band.height;
        run.bottom = -1;
        for (int row = 0; row < band.height; ++row) {
            for (int column = start; column <= end; ++column) {
                if (band.at(column, row) != 0) {
                    run.top = std::min(run.top, row);
                    run.bottom = std::max(run.bottom, row);
                    break;
                }
            }
        }
        if (run.bottom >= run.top) {
            runs.push_back(run);
        }
    }
    return runs;
}

std::vector<Stroke> glyph_strokes(const InkBand& band, const ColumnRun& run, double deg,
                                  const SkeletonThresholds& thresholds) {
    std::vector<Stroke> strokes;
    if (deg <= 0.0 || run.width() <= 0) {
        return strokes;
    }
    // 旧 v0 skeleton_printed.py::strokes：列投影峰值比例以上的列是竖笔候选，
    // 相邻若干 px 归为一笔，笔宽落在 thresholds.marks.stroke_* 带内才算数。
    std::vector<int> columns(static_cast<std::size_t>(run.width()), 0);
    int peak = 0;
    for (int offset = 0; offset < run.width(); ++offset) {
        const int column = run.x0 + offset;
        int count = 0;
        for (int row = 0; row < band.height; ++row) {
            if (band.at(column, row) != 0) {
                ++count;
            }
        }
        columns[static_cast<std::size_t>(offset)] = count;
        peak = std::max(peak, count);
    }
    if (peak <= 0) {
        return strokes;
    }
    std::vector<std::pair<int, int>> groups;
    int group_start = -1;
    int group_end = -1;
    for (int offset = 0; offset < run.width(); ++offset) {
        if (static_cast<double>(columns[static_cast<std::size_t>(offset)]) <
            thresholds.marks.stroke_peak_ratio * peak) {
            continue;
        }
        if (group_start < 0) {
            group_start = offset;
            group_end = offset;
        } else if (offset - group_end <=
                   std::max(
                       1, static_cast<int>(std::lround(thresholds.marks.stroke_merge_deg * deg)))) {
            group_end = offset;
        } else {
            groups.emplace_back(group_start, group_end);
            group_start = offset;
            group_end = offset;
        }
    }
    if (group_start >= 0) {
        groups.emplace_back(group_start, group_end);
    }
    for (const auto& [start, end] : groups) {
        const double width = static_cast<double>(end - start + 1);
        if (width / deg < thresholds.marks.stroke_min_width_deg ||
            width / deg > thresholds.marks.stroke_max_width_deg) {
            continue;
        }
        int top = band.height;
        int bottom = -1;
        for (int row = 0; row < band.height; ++row) {
            for (int offset = start; offset <= end; ++offset) {
                if (band.at(run.x0 + offset, row) != 0) {
                    top = std::min(top, row);
                    bottom = std::max(bottom, row);
                    break;
                }
            }
        }
        if (bottom < top) {
            continue;
        }
        Stroke stroke;
        stroke.center_x = static_cast<float>(run.x0 + (start + end) / 2.0);
        stroke.top = top;
        stroke.bottom = bottom;
        stroke.width = static_cast<float>(width);
        strokes.push_back(stroke);
    }
    return strokes;
}

std::vector<AccidentalKind> stroke_kinds(const std::vector<Stroke>& strokes, double deg,
                                         const SkeletonThresholds& thresholds) {
    std::vector<AccidentalKind> kinds;
    if (deg <= 0.0) {
        return kinds;
    }
    // 调号只有 ♭/♯：单笔=降号，双笔上下齐平=升号。错位双笔不可能是调号（调号没有 ♮），
    // 多半是两个相邻调号字形被误配，按单笔处理、第二个笔下一轮再判。
    std::size_t index = 0;
    while (index < strokes.size()) {
        const Stroke& first = strokes[index];
        const Stroke* second = index + 1 < strokes.size() ? &strokes[index + 1] : nullptr;
        if (second != nullptr &&
            (second->center_x - first.center_x) / deg <= thresholds.marks.stroke_pair_gap_deg) {
            const double top_offset = std::abs(static_cast<double>(first.top - second->top)) / deg;
            const double bottom_offset =
                std::abs(static_cast<double>(first.bottom - second->bottom)) / deg;
            if (top_offset <= thresholds.marks.stroke_align_tol_deg &&
                bottom_offset <= thresholds.marks.stroke_align_tol_deg) {
                kinds.push_back(AccidentalKind::kSharp);
                index += 2;
                continue;
            }
        }
        kinds.push_back(AccidentalKind::kFlat);
        ++index;
    }
    return kinds;
}

std::vector<GlyphComponent> text_glyphs(const InkBand& band, double deg,
                                        const SkeletonThresholds& thresholds) {
    std::vector<GlyphComponent> glyphs;
    const std::vector<GlyphComponent> components = glyph_components(band);
    for (const GlyphComponent& component : components) {
        const double height = static_cast<double>(component.height) / deg;
        if (height < thresholds.marks.text_glyph_min_height_deg ||
            height > thresholds.marks.text_glyph_max_height_deg) {
            continue;
        }
        const double width = static_cast<double>(component.width);
        if (width < thresholds.marks.text_glyph_min_aspect * component.height ||
            width > thresholds.marks.text_glyph_max_aspect * component.height) {
            continue;
        }
        if (static_cast<double>(component.area) <
            thresholds.marks.text_glyph_min_area_deg2 * deg * deg) {
            continue;
        }
        glyphs.push_back(component);
    }
    std::sort(glyphs.begin(), glyphs.end(),
              [](const GlyphComponent& a, const GlyphComponent& b) { return a.x < b.x; });
    return glyphs;
}

std::vector<std::vector<GlyphComponent>> tokenize(const std::vector<GlyphComponent>& glyphs,
                                                  double deg,
                                                  const SkeletonThresholds& thresholds) {
    std::vector<std::vector<GlyphComponent>> tokens;
    const double gap = thresholds.marks.text_token_gap_deg * deg;
    for (const GlyphComponent& glyph : glyphs) {
        if (!tokens.empty()) {
            const GlyphComponent& last = tokens.back().back();
            if (static_cast<double>(glyph.x - (last.x + last.width)) <= gap) {
                tokens.back().push_back(glyph);
                continue;
            }
        }
        tokens.emplace_back(1, glyph);
    }
    return tokens;
}

int box_containing(const std::vector<common::Rect>& boxes, int x) {
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        if (x >= boxes[index].x && x < boxes[index].x1()) {
            return static_cast<int>(index);
        }
    }
    if (!boxes.empty() && x >= boxes.back().x1()) {
        return static_cast<int>(boxes.size()) - 1;
    }
    return -1;
}

} // namespace aiaomr::skeleton::detail
