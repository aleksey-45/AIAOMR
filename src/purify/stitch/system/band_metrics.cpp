#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aiaomr::purify::detail {
namespace {

// 线块竖线 x：列内 >=85% 行是暗像素，连续列聚成线；宽 >6px 的粗块不算小节线。
// 与 row_fragments 的 block_barline_xs 同一判据（坐标换成 band 样本内）。
std::vector<int> barline_centers(const GrayImage& sample, int y0, int y1) {
    std::vector<int> centers;
    const int begin = std::max(0, y0);
    const int end = std::min(y1, sample.height);
    if (sample.width <= 0 || end - begin < 8) {
        return centers;
    }
    std::vector<int> columns;
    for (int x = 0; x < sample.width; ++x) {
        int dark = 0;
        for (int y = begin; y < end; ++y) {
            dark += sample.at(x, y) < 170 ? 1 : 0;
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
}

bool interval_has_content(const GrayImage& sample, int x0, int x1, int y0, int y1) {
    const int left = std::clamp(x0 + 2, 0, sample.width);
    const int right = std::clamp(x1 - 1, 0, sample.width);
    const int top = std::clamp(y0, 0, sample.height);
    const int bottom = std::clamp(y1, 0, sample.height);
    int dark = 0;
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            dark += sample.at(x, y) < 170 ? 1 : 0;
            if (dark >= 8) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

BandCompleteness band_completeness(const SystemBand& band, const GrayImage& sample,
                                   int sample_top) {
    BandCompleteness result;
    result.line_score = row_band_completeness(band);
    result.margin_ink = band.top_ink + band.bottom_ink;
    result.edge_clipped = band.clip_edge != ClipEdge::kNone;
    if (sample.empty()) {
        return result;
    }
    const double spacing = band_line_spacing(band);
    int y0 = 0;
    int y1 = sample.height;
    if (band.first_line_centers.size() >= 2) {
        const int margin = std::max(2, static_cast<int>(std::lround(spacing * 0.2)));
        y0 = band.first_line_centers.front() - sample_top - margin;
        y1 = band.first_line_centers.back() - sample_top +
             std::max(4, static_cast<int>(std::lround(spacing))) + margin;
    } else if (band.second_line_centers.size() >= 2) {
        const int margin = std::max(2, static_cast<int>(std::lround(spacing * 0.2)));
        y0 = band.second_line_centers.front() - sample_top - margin;
        y1 = band.second_line_centers.back() - sample_top +
             std::max(4, static_cast<int>(std::lround(spacing))) + margin;
    }
    y0 = std::clamp(y0, 0, sample.height);
    y1 = std::clamp(y1, 0, sample.height);
    if (y1 - y0 < 8) {
        return result;
    }
    const std::vector<int> bars = barline_centers(sample, y0, y1);
    result.barline_count = static_cast<int>(bars.size());
    if (bars.empty()) {
        return result;
    }
    result.first_bar_x = bars.front();
    result.last_bar_x = bars.back();
    if (result.first_bar_x <= 1 || result.last_bar_x >= sample.width - 2) {
        result.edge_clipped = true;
    }
    for (std::size_t index = 1; index < bars.size(); ++index) {
        if (interval_has_content(sample, bars[index - 1], bars[index], y0, y1)) {
            ++result.complete_measures;
        }
    }
    return result;
}

bool band_more_complete(const BandCompleteness& candidate, const BandCompleteness& kept) {
    if (candidate.line_score != kept.line_score) {
        return candidate.line_score > kept.line_score;
    }
    if (candidate.edge_clipped != kept.edge_clipped) {
        return !candidate.edge_clipped;
    }
    if (candidate.complete_measures != kept.complete_measures) {
        return candidate.complete_measures > kept.complete_measures;
    }
    if (candidate.barline_count != kept.barline_count) {
        return candidate.barline_count > kept.barline_count;
    }
    if (candidate.last_bar_x != kept.last_bar_x) {
        return candidate.last_bar_x > kept.last_bar_x;
    }
    if (candidate.first_bar_x != kept.first_bar_x) {
        return candidate.first_bar_x < kept.first_bar_x;
    }
    // 内容证据全平：保持当前/先出现版本。白边墨迹不再参与取舍——跨帧帧边/UI 噪声
    // 会让“同一页里更靠后的帧”无端替换本帧版本，产生横梁/小节号错位的接缝。
    return false;
}

} // namespace aiaomr::purify::detail