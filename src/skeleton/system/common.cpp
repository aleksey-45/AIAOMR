#include "common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

// S3 谱带证据提取与几何辅助：墨迹掩码（抹谱线）、连通域、列 run、竖笔/调号笔画，
// 以及谱表上方文字带的字形筛选/token 切分/格框定位。印刷数字模板在 marks/templates.cpp，
// 拍号数字模板在 timesig_digits.cpp。

namespace aiaomr::skeleton::detail {

double glyph_squared_norm(const GlyphCanvas& canvas) {
    double norm = 0.0;
    for (const float value : canvas.values) {
        norm += static_cast<double>(value) * value;
    }
    return norm;
}

double glyph_cosine(const GlyphCanvas& a, double norm_a, const GlyphCanvas& b, double norm_b) {
    if (!(norm_a > 0.0) || !(norm_b > 0.0)) {
        return 0.0;
    }
    double dot = 0.0;
    for (std::size_t index = 0; index < a.values.size(); ++index) {
        dot += static_cast<double>(a.values[index]) * b.values[index];
    }
    return dot / (std::sqrt(norm_a) * std::sqrt(norm_b));
}

std::vector<GlyphComponent> glyph_components(const InkBand& band) {
    std::vector<GlyphComponent> components;
    if (band.empty()) {
        return components;
    }
    cv::Mat mask(band.height, band.width, CV_8UC1);
    if (!band.line_rows.empty()) {
        // 预计算行掩码：线带行整行清零，其余行直接复制 band.bits（0/1）。
        for (int row = 0; row < band.height; ++row) {
            uchar* target = mask.ptr<uchar>(row);
            if (band.line_rows[static_cast<std::size_t>(row)] != 0) {
                std::memset(target, 0, static_cast<std::size_t>(band.width));
            } else {
                std::memcpy(target, band.bits.data() + static_cast<std::size_t>(row) * band.width,
                            static_cast<std::size_t>(band.width));
            }
        }
    } else {
        for (int row = 0; row < band.height; ++row) {
            for (int column = 0; column < band.width; ++column) {
                mask.at<uchar>(row, column) = band.at_without_line_rows(column, row) != 0 ? 1 : 0;
            }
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
    if (!band.line_rows.empty()) {
        const uint8_t* bits = band.bits.data();
        for (int column = 0; column < band.width; ++column) {
            for (int row = 0; row < band.height; ++row) {
                if (band.line_rows[static_cast<std::size_t>(row)] == 0 &&
                    bits[static_cast<std::size_t>(row) * band.width +
                         static_cast<std::size_t>(column)] != 0) {
                    ink_columns.push_back(column);
                    break;
                }
            }
        }
    } else {
        for (int column = 0; column < band.width; ++column) {
            for (int row = 0; row < band.height; ++row) {
                if (band.at_without_line_rows(column, row) != 0) {
                    ink_columns.push_back(column);
                    break;
                }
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
                if (band.at_without_line_rows(column, row) != 0) {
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
            if (band.at_without_line_rows(column, row) != 0) {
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
                if (band.at_without_line_rows(run.x0 + offset, row) != 0) {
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

std::vector<GlyphComponent> filter_text_glyphs(const std::vector<GlyphComponent>& components,
                                               double deg, const SkeletonThresholds& thresholds) {
    std::vector<GlyphComponent> glyphs;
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

std::vector<GlyphComponent> text_glyphs(const InkBand& band, double deg,
                                        const SkeletonThresholds& thresholds) {
    return filter_text_glyphs(glyph_components(band), deg, thresholds);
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
