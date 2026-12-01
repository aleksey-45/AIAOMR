#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "row_model.hpp"

namespace aiaomr::purify::detail {
namespace {

// partial 上下合并：竖线 x 对齐得分下限、TAB 弦距容差、至少重叠行数、合并高/参考高区间。
constexpr double kPartialBarlineMinMatch = 0.05;
// 跨帧补缝/弦距校验：按 deg（staff spacing）归一，不按固定 px/行数。
constexpr double kPartialSpacingToleranceDeg = 0.15;
constexpr double kPartialMaxGapDeg = 8.0;
constexpr double kPartialMinHeightRatio = 0.70;
constexpr double kPartialMaxHeightRatio = 2.00;

template <typename T> T median_of(std::vector<T> values) {
    if (values.empty()) {
        return T{};
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    if (values.size() % 2 == 1) {
        return values[middle];
    }
    return static_cast<T>(
        (static_cast<double>(values[middle - 1]) + static_cast<double>(values[middle])) / 2.0);
}

// 从线中心序列里取最接近“预期线距”的连续 count 根（剔除页边残留/漏检造成的杂线）。
std::vector<int> clean_line_centers(const std::vector<int>& centers, int count,
                                    double expected_spacing) {
    if (centers.empty() || count <= 0) {
        return {};
    }
    const int size = static_cast<int>(centers.size());
    const int window = std::min(count, size);
    if (window <= 1) {
        return {centers[0]};
    }
    if (size <= window) {
        return centers;
    }
    int best_begin = 0;
    double best_error = 1e9;
    for (int begin = 0; begin + window <= size; ++begin) {
        std::vector<int> gaps;
        gaps.reserve(static_cast<std::size_t>(window - 1));
        for (int index = begin + 1; index < begin + window; ++index) {
            gaps.push_back(centers[static_cast<std::size_t>(index)] -
                           centers[static_cast<std::size_t>(index - 1)]);
        }
        std::sort(gaps.begin(), gaps.end());
        const double median = static_cast<double>(gaps[gaps.size() / 2]);
        const double error = std::fabs(median - expected_spacing);
        if (error < best_error) {
            best_error = error;
            best_begin = begin;
        }
    }
    return std::vector<int>(centers.begin() + best_begin, centers.begin() + best_begin + window);
}

// 竖线（小节线）x 对齐得分：分别取两端“上帧 staff 块”和“下帧 TAB 块”里整列都墨的窄列
// （按连续列聚成线，宽度 >6 的粗块不算小节线），统计上帧竖线能在下帧找到 ±3px 内对应竖线
// 的比例。同一行的 staff 与 TAB 共享小节线 x，不同行的小节线位置不同 → 用来排除错配。
double barline_match_score(const GrayImage& upper, const SystemBand& upper_band,
                           const GrayImage& lower, const SystemBand& lower_band,
                           double staff_spacing) {
    const auto barline_centers = [](const GrayImage& gray, int y0, int y1) {
        std::vector<int> centers;
        const int begin = std::max(0, y0);
        const int end = std::min(y1, gray.height);
        if (end - begin < 8) {
            return centers;
        }
        std::vector<int> columns;
        for (int x = 0; x < gray.width; ++x) {
            int dark = 0;
            for (int y = begin; y < end; ++y) {
                dark += gray.at(x, y) < 170 ? 1 : 0;
            }
            if (dark * 100 >= (end - begin) * 85) {
                columns.push_back(x);
            }
        }
        for (std::size_t index = 0; index < columns.size();) {
            std::size_t run_end = index;
            while (run_end + 1 < columns.size() && columns[run_end + 1] == columns[run_end] + 1) {
                ++run_end;
            }
            const int width = columns[run_end] - columns[index] + 1;
            if (width <= 6) {
                centers.push_back((columns[index] + columns[run_end]) / 2);
            }
            index = run_end + 1;
        }
        return centers;
    };
    const int staff_margin = std::max(2, static_cast<int>(std::lround(staff_spacing * 0.2)));
    const int staff_bottom =
        upper_band.first_line + static_cast<int>(std::lround(staff_spacing * 4.0));
    const std::vector<int> upper_centers =
        barline_centers(upper, upper_band.first_line - staff_margin, staff_bottom + staff_margin);
    const std::vector<int> lower_tab = drop_edge_centers(lower_band.second_line_centers);
    if (lower_tab.size() < 2) {
        return 0.0;
    }
    const std::vector<int> lower_centers =
        barline_centers(lower, lower_tab.front() - staff_margin, lower_tab.back() + staff_margin);
    if (upper_centers.size() < 2 || lower_centers.empty()) {
        return 0.0;
    }
    std::size_t matched = 0;
    for (const int center : upper_centers) {
        for (const int other : lower_centers) {
            if (std::abs(center - other) <= 3) {
                ++matched;
                break;
            }
        }
    }
    return static_cast<double>(matched) / static_cast<double>(upper_centers.size());
}
} // namespace

RowLayoutPrior estimate_row_prior(const std::vector<FrameBands>& frames,
                                  const std::vector<RowRef>& complete_rows) {
    RowLayoutPrior prior;
    std::vector<double> staff_gaps;
    std::vector<double> tab_gaps;
    std::vector<double> staff_to_tab;
    std::vector<int> tab_counts;
    std::vector<int> heights;
    for (const RowRef& row : complete_rows) {
        const SystemBand& band = frames[row.frame].bands[row.band];
        if (band.first_line_centers.size() >= 2) {
            const std::vector<int>& centers = band.first_line_centers;
            for (std::size_t index = 1; index < centers.size(); ++index) {
                staff_gaps.push_back(static_cast<double>(centers[index] - centers[index - 1]));
            }
            if (!band.second_line_centers.empty()) {
                staff_to_tab.push_back(static_cast<double>(band.second_line_centers.front() -
                                                           band.first_line_centers.front()));
            }
        }
        if (band.second_line_centers.size() >= 2) {
            const std::vector<int>& centers = band.second_line_centers;
            for (std::size_t index = 1; index < centers.size(); ++index) {
                tab_gaps.push_back(static_cast<double>(centers[index] - centers[index - 1]));
            }
        }
        if (band.tab_lines > 0) {
            tab_counts.push_back(band.tab_lines);
        }
        heights.push_back(band.y1 - band.y0);
    }
    prior.staff_spacing = median_of(staff_gaps);
    prior.tab_spacing = median_of(tab_gaps);
    prior.staff_to_tab = median_of(staff_to_tab);
    if (!tab_counts.empty()) {
        std::sort(tab_counts.begin(), tab_counts.end());
        // 众数（并列取较大），避免个别带多检 1 根线影响。
        int best_count = tab_counts.front();
        std::size_t best_hits = 0;
        for (std::size_t index = 0; index < tab_counts.size();) {
            std::size_t end = index;
            while (end < tab_counts.size() && tab_counts[end] == tab_counts[index]) {
                ++end;
            }
            if (end - index >= best_hits) {
                best_hits = end - index;
                best_count = tab_counts[index];
            }
            index = end;
        }
        prior.tab_lines = best_count;
    }
    prior.height = median_of(heights);
    prior.valid = prior.staff_spacing > 0.0 && prior.tab_spacing > 0.0 &&
                  prior.staff_to_tab > 0.0 && prior.tab_lines > 0;
    return prior;
}

// 去掉贴帧顶的假线（帧边/裁切边常被检成一根“线”）。
std::vector<int> drop_edge_centers(const std::vector<int>& centers) {
    std::vector<int> cleaned;
    cleaned.reserve(centers.size());
    for (const int center : centers) {
        if (center <= 1) {
            continue;
        }
        cleaned.push_back(center);
    }
    return cleaned;
}

// partial 合并候选 → RowCandidate；不合条件返回 nullopt。
std::optional<RowCandidate> plan_partial_merge(const std::vector<FrameBands>& frames,
                                               std::span<const common::Image> images,
                                               const std::vector<GrayImage>& grays,
                                               std::size_t upper_frame, std::size_t upper_band,
                                               std::size_t lower_frame, std::size_t lower_band,
                                               const RowLayoutPrior& prior) {
    if (prior.tab_lines <= 0 || prior.staff_spacing <= 0.0 || prior.tab_spacing <= 0.0) {
        return std::nullopt; // 行结构未知：不猜（宁可不合并）
    }
    const SystemBand& upper_band_data = frames[upper_frame].bands[upper_band];
    const SystemBand& lower_band_data = frames[lower_frame].bands[lower_band];
    const common::Image& upper_image = images[upper_frame];
    const GrayImage& upper_gray = grays[upper_frame];
    const GrayImage& lower_gray = grays[lower_frame];
    // 上帧是帧底切半：staff 可见、TAB 缺失或被切；下帧是帧顶切半：staff 被切、TAB 可见。
    const int upper_staff_target =
        std::min(static_cast<int>(upper_band_data.first_line_centers.size()),
                 kRowCompleteStaffLines - lower_band_data.staff_lines);
    const std::vector<int> upper_staff = clean_line_centers(
        upper_band_data.first_line_centers, upper_staff_target, prior.staff_spacing);
    if (upper_staff.size() < 4) {
        return std::nullopt;
    }
    const std::vector<int> lower_tab = clean_line_centers(
        drop_edge_centers(lower_band_data.second_line_centers), prior.tab_lines, prior.tab_spacing);
    if (lower_tab.size() < 2) {
        return std::nullopt;
    }
    const int upper_staff_count = static_cast<int>(upper_staff.size());
    const int upper_tab_count =
        std::min(static_cast<int>(upper_band_data.second_line_centers.size()), prior.tab_lines);
    const int lower_tab_count = static_cast<int>(lower_tab.size());
    if (upper_staff_count + lower_band_data.staff_lines != kRowCompleteStaffLines) {
        return std::nullopt;
    }
    if (upper_tab_count + lower_tab_count != prior.tab_lines) {
        return std::nullopt;
    }
    const int staff_first = upper_staff.front();
    // 布局先验优先用“上帧自己的完整行”量出的 staff1→tab1：同一张截图内行布局一致，
    // 比全局中位数更稳（逐行布局抖动时全局中位数会让接缝偏几个 px）。
    double local_staff_to_tab = prior.staff_to_tab;
    double local_tab_spacing = prior.tab_spacing;
    for (const SystemBand& other_band : frames[upper_frame].bands) {
        if (!band_is_complete_row(other_band) || other_band.first_line_centers.empty() ||
            other_band.second_line_centers.size() < 2) {
            continue;
        }
        local_staff_to_tab = static_cast<double>(other_band.second_line_centers.front() -
                                                 other_band.first_line_centers.front());
        std::vector<double> local_gaps;
        for (std::size_t index = 1; index < other_band.second_line_centers.size(); ++index) {
            local_gaps.push_back(static_cast<double>(other_band.second_line_centers[index] -
                                                     other_band.second_line_centers[index - 1]));
        }
        local_tab_spacing = median_of(local_gaps);
        break;
    }
    // 上帧已有部分 TAB 弦时，从它的实际位置续推；否则用布局先验。
    double predicted_tab_first = static_cast<double>(staff_first) + local_staff_to_tab;
    if (upper_tab_count > 0 && !upper_band_data.second_line_centers.empty()) {
        predicted_tab_first =
            static_cast<double>(upper_staff.front() + (upper_band_data.second_line_centers.front() -
                                                       upper_band_data.first_line_centers.front()));
    }
    predicted_tab_first += static_cast<double>(upper_tab_count) * local_tab_spacing;
    const int lower_shift = static_cast<int>(std::lround(predicted_tab_first)) - lower_tab.front();
    // 两帧可能刚好没有重叠（帧缝落在 staff→TAB 之间的大空白里），允许最多 kPartialMaxGapRows
    // 行的无覆盖区，合成时补白；超过则说明配对/几何不对。
    const double max_gap_rows = kPartialMaxGapDeg * std::max(1.0, prior.staff_spacing);
    if (lower_shift < 0 ||
        lower_shift > upper_image.height + static_cast<int>(std::lround(max_gap_rows))) {
        return std::nullopt;
    }
    // TAB 弦距/残差校验：下帧最后一根弦在上帧坐标里应落在按先验推算的位置。
    const double predicted_last_tab = staff_first + local_staff_to_tab +
                                      static_cast<double>(prior.tab_lines - 1) * local_tab_spacing;
    const double actual_last_tab = static_cast<double>(lower_tab.back() + lower_shift);
    const double spacing_tolerance =
        kPartialSpacingToleranceDeg * std::max(1.0, prior.staff_spacing);
    if (std::fabs(actual_last_tab - predicted_last_tab) > spacing_tolerance) {
        return std::nullopt;
    }
    const double barline_score = barline_match_score(upper_gray, upper_band_data, lower_gray,
                                                     lower_band_data, prior.staff_spacing);
    if (barline_score < kPartialBarlineMinMatch) {
        return std::nullopt;
    }
    // 上帧行顶：从 first_line 往上找号行内容块顶（不越过上一条系统带底）。
    const int previous_bound = upper_band > 0 ? frames[upper_frame].bands[upper_band - 1].y1 : 0;
    const int upper_y0 = find_content_top(upper_gray, previous_bound, upper_band_data.first_line);
    if (upper_y0 < 0 || upper_y0 >= upper_band_data.first_line) {
        return std::nullopt;
    }
    // 号行证据：staff 第 1 线以上的号行条墨迹率（结构证据；不由单点墨迹放行）。
    long number_ink = 0;
    const int number_rows = std::max(0, upper_band_data.first_line - upper_y0);
    for (int y = upper_y0; y < upper_band_data.first_line; ++y) {
        const uint8_t* row = upper_gray.pixels.data() + upper_gray.index(0, y);
        for (int x = 0; x < upper_gray.width; ++x) {
            number_ink += row[x] < 170 ? 1 : 0;
        }
    }
    if (!number_row_strip_ink_present(upper_gray, number_rows, number_ink)) {
        return std::nullopt;
    }
    const int extra_bottom = band_extra_bottom(images[lower_frame].height, band_line_spacing(lower_band_data));
    int lower_end = std::min(images[lower_frame].height, lower_band_data.y1 + extra_bottom);
    if (lower_band + 1 < frames[lower_frame].bands.size()) {
        lower_end = std::min(lower_end, frames[lower_frame].bands[lower_band + 1].y0);
    }
    if (lower_end <= lower_band_data.y0) {
        return std::nullopt;
    }
    const int merged_height = lower_shift + lower_end - upper_y0;
    const double height_ratio =
        static_cast<double>(merged_height) / static_cast<double>(std::max(1, prior.height));
    if (height_ratio < kPartialMinHeightRatio || height_ratio > kPartialMaxHeightRatio) {
        return std::nullopt;
    }
    RowCandidate candidate;
    candidate.frame = upper_frame;
    candidate.band = upper_band;
    candidate.merged = true;
    candidate.lower_frame = lower_frame;
    candidate.lower_band = lower_band;
    candidate.upper_y0 = upper_y0;
    candidate.lower_skip = 0;
    candidate.lower_end = lower_end;
    candidate.lower_shift = lower_shift;
    candidate.confidence = barline_score;
    candidate.merged_from.push_back(
        MergePart{static_cast<int>(upper_frame), upper_y0, upper_image.height});
    candidate.merged_from.push_back(MergePart{static_cast<int>(lower_frame), 0, lower_end});
    // 合成灰度样本（页面坐标以上帧为准，t 从 upper_y0 起）：上帧 → 下帧；两帧之间留白。
    candidate.sample.width = std::min(upper_gray.width, lower_gray.width);
    candidate.sample.height = merged_height;
    candidate.sample.pixels.assign(static_cast<std::size_t>(candidate.sample.width) *
                                       static_cast<std::size_t>(candidate.sample.height),
                                   255);
    for (int offset = 0; offset < merged_height; ++offset) {
        const int coordinate = upper_y0 + offset;
        const uint8_t* source = nullptr;
        if (coordinate < upper_gray.height && coordinate >= 0) {
            source = upper_gray.pixels.data() + upper_gray.index(0, coordinate);
        } else {
            const int lower_row = coordinate - lower_shift;
            if (lower_row >= 0 && lower_row < lower_gray.height) {
                source = lower_gray.pixels.data() + lower_gray.index(0, lower_row);
            }
        }
        if (source == nullptr) {
            continue;
        }
        std::copy(source, source + candidate.sample.width,
                  candidate.sample.pixels.data() + candidate.sample.index(0, offset));
    }
    candidate.meta.y0 = 0;
    candidate.meta.y1 = merged_height;
    candidate.meta.first_line = upper_band_data.first_line - upper_y0;
    candidate.meta.staff_lines = kRowCompleteStaffLines;
    candidate.meta.tab_lines = upper_tab_count + lower_tab_count;
    candidate.meta.first_line_centers.reserve(upper_staff.size());
    for (const int center : upper_staff) {
        candidate.meta.first_line_centers.push_back(center - upper_y0);
    }
    candidate.meta.second_line_centers.reserve(static_cast<std::size_t>(candidate.meta.tab_lines));
    for (const int center : upper_band_data.second_line_centers) {
        const int shifted = center - upper_y0;
        if (shifted >= 0 && shifted < merged_height) {
            candidate.meta.second_line_centers.push_back(shifted);
        }
    }
    for (const int center : lower_tab) {
        const int shifted = center + lower_shift - upper_y0;
        if (shifted >= 0 && shifted < merged_height) {
            candidate.meta.second_line_centers.push_back(shifted);
        }
    }
    std::sort(candidate.meta.second_line_centers.begin(), candidate.meta.second_line_centers.end());
    // 上下白边墨迹：按样本顶部 1/4 与底部 1/8 统计（只作代表行取舍的辅助分）。
    const int top_strip = std::max(8, merged_height / 4);
    const int bottom_strip = std::max(8, merged_height / 8);
    for (int y = 0; y < std::min(merged_height, top_strip); ++y) {
        const uint8_t* row = candidate.sample.pixels.data() + candidate.sample.index(0, y);
        for (int x = 0; x < candidate.sample.width; ++x) {
            candidate.meta.top_ink += row[x] < 170 ? 1 : 0;
        }
    }
    for (int y = std::max(0, merged_height - bottom_strip); y < merged_height; ++y) {
        const uint8_t* row = candidate.sample.pixels.data() + candidate.sample.index(0, y);
        for (int x = 0; x < candidate.sample.width; ++x) {
            candidate.meta.bottom_ink += row[x] < 170 ? 1 : 0;
        }
    }
    return candidate;
}
} // namespace aiaomr::purify::detail
