#include "../tab_digits_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

// TAB 数字块的字形候选：连通域形状初筛（数字带/括号/闷音 X）、落弦、滑弦斜线剔除、
// 同弦相邻字形合并成块。读字形与原因码在 blocks。

namespace aiaomr::measure::detail {

namespace {

// 括号判据：统一一套 deg 包络，不按 P/V 切换；括号应窄而高。
constexpr double kParenMinHeightDeg = 0.80;
constexpr double kParenMaxHeightDeg = 1.60;
constexpr double kParenMaxWidthDeg = 0.35;
// 括号是弧线，没有贯穿全高的竖笔；品数字 "1" 是竖笔（单列墨迹高度≈全高）。
constexpr double kParenMaxColumnInkRatio = 0.92;

bool is_paren_shaped(int width, int height, int max_column_ink, double spacing,
                     const MeasureThresholds& thresholds) {
    (void)thresholds;
    if (spacing <= 0.0 || width <= 0 || height <= 0) {
        return false;
    }
    const double h = static_cast<double>(height);
    const double w = static_cast<double>(width);
    const bool in_envelope = w <= kParenMaxWidthDeg * spacing &&
                             h >= kParenMinHeightDeg * spacing && h <= kParenMaxHeightDeg * spacing;
    // 窄高的 "1" 也落在这个包络里（da_shi 视频字体：w=0.345 spacing、h=0.86 spacing），
    // 但它的竖笔列墨迹高度≈字形高；括号的弧线单列最多 0.75–0.88 倍字高。
    const bool no_vertical_stem = static_cast<double>(max_column_ink) < kParenMaxColumnInkRatio * h;
    return in_envelope && no_vertical_stem;
}

// 闷音 X 比品数更宽更高（实测约 0.85x0.90 弦距；P/V 通用固定带）。
bool is_mute_candidate(int width, int height, int area, double spacing, double min_area) {
    if (spacing <= 0.0 || width <= 0 || height <= 0) {
        return false;
    }
    const double width_deg = static_cast<double>(width) / spacing;
    const double height_deg = static_cast<double>(height) / spacing;
    return width_deg >= 0.55 && width_deg <= 1.45 && height_deg >= 0.65 && height_deg <= 1.55 &&
           static_cast<double>(width) <= 1.8 * height &&
           static_cast<double>(height) <= 1.8 * width && static_cast<double>(area) >= min_area;
}

} // namespace

std::vector<Candidate> build_tab_candidates(const TabBand& band,
                                            const std::vector<float>& tab_lines, double spacing,
                                            const MeasureThresholds& thresholds) {
    const ComponentMap& map = band.map;
    const MeasureThresholds::TabDigits& digits = thresholds.tab_digits;
    // 尺寸带的 deg 字段本身就是“TAB 弦距的倍数”，P/V 共用。块宽/字形高
    // 再加一条无量纲 aspect 带：单字≈0.6–0.75、两位粘连块可到 ~1.5，过宽/过细残片挡掉。
    const double min_width = digits.block_width_min_deg * spacing;
    const double max_width = digits.block_width_max_deg * spacing;
    const double min_height = digits.block_height_min_deg * spacing;
    const double max_height = digits.block_height_max_deg * spacing;
    const double min_area = digits.block_min_area_deg2 * spacing * spacing;
    const double max_line_distance = digits.string_center_max_deg * spacing;
    constexpr double kBlockAspectMin = 0.20;
    constexpr double kBlockAspectMax = 1.60;

    std::vector<Candidate> candidates;
    candidates.reserve(map.components.size());
    for (std::size_t index = 0; index < map.components.size(); ++index) {
        const Component& component = map.components[index];
        const double glyph_aspect =
            component.height > 0 ? static_cast<double>(component.width) / component.height : 0.0;
        const bool glyph_shaped = static_cast<double>(component.width) >= min_width &&
                                  static_cast<double>(component.width) <= max_width &&
                                  static_cast<double>(component.height) >= min_height &&
                                  static_cast<double>(component.height) <= max_height &&
                                  glyph_aspect >= kBlockAspectMin &&
                                  glyph_aspect <= kBlockAspectMax &&
                                  static_cast<double>(component.area) >= min_area;
        // 括号判据需要形状证据（列墨迹分布），先取本连通域的 mask。
        const std::vector<uint8_t> mask =
            component_mask(map, static_cast<int>(index), component.x, component.y, component.width,
                           component.height);
        int max_column_ink = 0;
        for (int column = 0; column < component.width; ++column) {
            int ink = 0;
            for (int row = 0; row < component.height; ++row) {
                ink += mask[static_cast<std::size_t>(row) * component.width + column] != 0 ? 1 : 0;
            }
            max_column_ink = std::max(max_column_ink, ink);
        }
        const bool paren =
            is_paren_shaped(component.width, component.height, max_column_ink, spacing, thresholds);
        // 闷音 X 比数字更宽更高（实测约 1.0x1.1 弦距），单独给一条候选带；
        // 宽扁的波浪线/连音线仍被宽高比与上限挡掉。
        const bool x_shaped =
            !glyph_shaped && !paren &&
            is_mute_candidate(component.width, component.height, component.area, spacing, min_area);
        if (std::getenv("AIAOMR_DEBUG_TAB") != nullptr) {
            std::fprintf(
                stderr,
                "[tab-cand] x=%d y=%d w=%d h=%d area=%d aspect=%.2f shaped=%d paren=%d "
                "xlike=%d spacing=%.1f min_w=%.1f max_w=%.1f min_h=%.1f max_h=%.1f "
                "min_area=%.1f line=%d\n",
                component.x, band.top + component.y, component.width, component.height,
                component.area, glyph_aspect, glyph_shaped ? 1 : 0, paren ? 1 : 0, x_shaped ? 1 : 0,
                spacing, min_width, max_width, min_height, max_height, min_area,
                nearest_line(tab_lines,
                             static_cast<double>(band.top) + component.y + component.height / 2.0,
                             max_line_distance));
        }
        if (!glyph_shaped && !paren && !x_shaped) {
            continue;
        }
        Candidate candidate;
        candidate.x = component.x;
        candidate.y = band.top + component.y;
        candidate.width = component.width;
        candidate.height = component.height;
        candidate.label = static_cast<int>(index);
        candidate.paren = paren;
        candidate.x_like = x_shaped;
        const double center_y = static_cast<double>(candidate.y) + candidate.height / 2.0;
        candidate.line = nearest_line(tab_lines, center_y, max_line_distance);
        candidate.mask = mask;
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

void filter_slide_candidates(std::vector<Candidate>& candidates,
                             const std::vector<float>& tab_lines,
                             const MeasureThresholds::TabDigits& digits) {
    // 滑弦斜线剔除：同弦内宽高比近方形（宽 >= 高 x slide_width_ratio）且不高于该弦候选
    // 高度中位的是 `/`、`\`，不是品数。数字字形实测宽高比 0.33–0.74、闷音 X 0.83，斜线
    // 0.96–1.00；视频/量化后斜线与数字等高，只按“比中位高明显矮”会漏掉这类全高斜线。
    std::vector<std::vector<int>> heights_by_line(tab_lines.size());
    for (const Candidate& candidate : candidates) {
        if (candidate.line >= 0 && !candidate.paren) {
            heights_by_line[static_cast<std::size_t>(candidate.line)].push_back(candidate.height);
        }
    }
    std::vector<double> medians(heights_by_line.size(), 0.0);
    for (std::size_t line = 0; line < heights_by_line.size(); ++line) {
        medians[line] = median_int(heights_by_line[line]);
    }
    std::vector<Candidate> kept;
    kept.reserve(candidates.size());
    for (Candidate& candidate : candidates) {
        if (candidate.line >= 0 && !candidate.paren) {
            const double median = medians[static_cast<std::size_t>(candidate.line)];
            const bool slash_aspect =
                static_cast<double>(candidate.width) >=
                digits.slide_width_ratio * static_cast<double>(std::max(1, candidate.height));
            const bool not_taller_than_digits = static_cast<double>(candidate.height) <= median;
            if (median > 0.0 && slash_aspect && not_taller_than_digits) {
                continue;
            }
        }
        kept.push_back(std::move(candidate));
    }
    candidates = std::move(kept);
}

std::vector<std::vector<Candidate*>>
group_tab_candidates(std::vector<Candidate>& candidates, double spacing,
                     const MeasureThresholds::TabDigits& digits) {
    // 按（弦线, x）排序后，把同弦、间隙 ≤ glyph_gap_deg 的相邻字形并成块。
    std::vector<Candidate*> ordered;
    ordered.reserve(candidates.size());
    for (Candidate& candidate : candidates) {
        ordered.push_back(&candidate);
    }
    std::sort(ordered.begin(), ordered.end(), [](const Candidate* left, const Candidate* right) {
        const int left_line = line_sort_key(*left);
        const int right_line = line_sort_key(*right);
        if (left_line != right_line) {
            return left_line < right_line;
        }
        return left->x < right->x;
    });
    std::vector<std::vector<Candidate*>> groups;
    const double merge_gap = digits.glyph_gap_deg * spacing;
    for (Candidate* candidate : ordered) {
        if (!groups.empty()) {
            Candidate* previous = groups.back().back();
            const bool same_line = candidate->line >= 0 && candidate->line == previous->line;
            const double gap = static_cast<double>(candidate->x) -
                               static_cast<double>(previous->x + previous->width);
            // X 候选（闷音/波浪线）不并进数字块：X 必须单独分类，波浪线也不应污染数字块。
            if (same_line && gap <= merge_gap && !candidate->x_like && !previous->x_like) {
                groups.back().push_back(candidate);
                continue;
            }
        }
        groups.push_back({candidate});
    }
    return groups;
}

} // namespace aiaomr::measure::detail
