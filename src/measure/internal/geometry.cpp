#include "../internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aiaomr::measure::detail {
namespace {

// 线位允许少量越界：skeleton 裁片按 crop_margin_deg 外扩，线位是页面坐标减框顶，
// 亚像素取整可能落到 [-1, h+1]；这里给 4px 余量，仍能抓住线位整体错位的坏裁片。
constexpr double kLineEdgeTolerancePx = 4.0;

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
                                 const std::vector<float>& staff_lines,
                                 const std::vector<float>& tab_lines,
                                 const MeasureContext& context) {
    if (staff_lines.empty()) {
        return {LineCheck::kFatal, "missing_staff_lines"};
    }
    if (tab_lines.empty()) {
        return {LineCheck::kFatal, "missing_tab_lines"};
    }
    if (!all_finite(staff_lines) || !all_finite(tab_lines)) {
        return {LineCheck::kFatal, "non_finite_lines"};
    }
    if (!strictly_increasing(staff_lines) || !strictly_increasing(tab_lines)) {
        return {LineCheck::kFatal, "non_monotonic_lines"};
    }
    const double top = -kLineEdgeTolerancePx;
    const double bottom = static_cast<double>(image.height) + kLineEdgeTolerancePx;
    for (const float y : staff_lines) {
        if (static_cast<double>(y) < top || static_cast<double>(y) > bottom) {
            return {LineCheck::kFatal, "staff_lines_outside_crop"};
        }
    }
    for (const float y : tab_lines) {
        if (static_cast<double>(y) < top || static_cast<double>(y) > bottom) {
            return {LineCheck::kFatal, "tab_lines_outside_crop"};
        }
    }
    // 弦数来自 skeleton meta，裁片 TAB 线数来自像素；两者不一致说明裁片被切/拼接缺弦，
    // 能读但不该硬判，交给 abstain 并在 review 里可见（V/hanabi 拼接缺陷即此类）。
    if (static_cast<int>(tab_lines.size()) != context.strings) {
        return {LineCheck::kAbstain, "tab_strings_mismatch"};
    }
    return {LineCheck::kOk, {}};
}

std::string overlay_file_name(int index) {
    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), "measure_%03d.overlay.png", index);
    return buffer;
}

ResultSummary summarize(const MeasureResult& result) {
    ResultSummary summary;
    summary.measures = static_cast<int>(result.measures.size());
    for (const MeasureData& data : result.measures) {
        summary.beats += static_cast<int>(data.beats.size());
        for (const Beat& beat : data.beats) {
            summary.notes += static_cast<int>(beat.notes.size());
        }
        if (data.abstain.has_value()) {
            ++summary.abstained;
        }
    }
    return summary;
}

}  // namespace aiaomr::measure::detail
