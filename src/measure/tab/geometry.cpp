#include "../internal.hpp"
#include "tab_digits_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aiaomr::measure::detail {
namespace {

// 线位允许少量越界：skeleton 裁片按 crop_margin_deg 外扩，线位是页面坐标减框顶，
// 亚像素取整可能落到 [-1, h+1]；容差按 0.2×TAB 弦距给，而不是固定 px。

bool strictly_increasing(const std::vector<float>& lines) {
    for (std::size_t index = 1; index < lines.size(); ++index) {
        if (!(lines[index] > lines[index - 1])) {
            return false;
        }
    }
    return true;
}

bool all_finite(const std::vector<float>& lines) {
    return std::all_of(lines.begin(), lines.end(),
                       [](float value) { return std::isfinite(value); });
}

}  // namespace

LineGeometry check_line_geometry(const common::Image& image,
                                 const std::vector<float>& tab_lines,
                                 const MeasureContext& context) {
    // 0/1 条线都无法构成 TAB 弦带（1 条线也没有弦距可算）；与空线位同码，由
    // read_measure 转成 E_MEASURE_FAILED，不进入扫描、不猜。
    if (tab_lines.size() < 2) {
        return {LineCheck::kFatal, "missing_tab_lines"};
    }
    if (!all_finite(tab_lines)) {
        return {LineCheck::kFatal, "non_finite_lines"};
    }
    if (!strictly_increasing(tab_lines)) {
        return {LineCheck::kFatal, "non_monotonic_lines"};
    }
    const double spacing = tab_spacing(tab_lines);
    const double tolerance = std::max(1.0, 0.2 * spacing);
    const double top = -tolerance;
    const double bottom = static_cast<double>(image.height) + tolerance;
    for (const float y : tab_lines) {
        if (static_cast<double>(y) < top || static_cast<double>(y) > bottom) {
            return {LineCheck::kFatal, "tab_lines_outside_crop"};
        }
    }
    // 弦数来自 skeleton meta，裁片 TAB 线数来自像素；两者不一致说明裁片被切/拼接缺弦，
    // 能读但不该硬判，交给 abstain 并在 review 里可见（V 视频拼接缺陷即此类）。
    if (static_cast<int>(tab_lines.size()) != context.strings) {
        return {LineCheck::kAbstain, "tab_strings_mismatch"};
    }
    return {LineCheck::kOk, {}};
}

ResultSummary summarize(const MeasureResult& result) {
    ResultSummary summary;
    // cells 是唯一真源：summary 只统计有 TAB 子结果的格子，与旧 measures 向量口径一致。
    for (const MeasureCell& cell : result.cells) {
        if (!cell.measure.has_value()) {
            continue;
        }
        const MeasureData& data = *cell.measure;
        ++summary.cells;
        summary.columns += static_cast<int>(data.columns.size());
        for (const TabColumn& column : data.columns) {
            summary.notes += static_cast<int>(column.notes.size());
        }
        if (data.abstain.has_value()) {
            ++summary.abstained;
        }
    }
    return summary;
}

}  // namespace aiaomr::measure::detail
