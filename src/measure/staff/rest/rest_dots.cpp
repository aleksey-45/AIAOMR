#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "../../internal/dot_scan.hpp"
#include "../rest_internal.hpp"
#include "../staff_common.hpp"

namespace aiaomr::measure::detail::rest {

void detect_rest_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                      std::vector<StaffRest>& rests) {
    if (binary.empty() || deg <= 0.0 || rests.empty()) {
        return;
    }
    // 休止附点与音符附点共用同一候选集合；尺寸带复用 Dots 默认值（实测一致）。
    const cv::Mat glyph_ink = staff::glyph_ink_without_staff_lines(binary, staff_lines);
    std::vector<staff::DotCandidate> candidates =
        staff::collect_dot_candidates_from_ink(glyph_ink, deg, StaffSymbolOptions::Dots{});
    if (candidates.empty()) {
        return;
    }

    for (StaffRest& rest : rests) {
        const double rest_center_y = rest.box.y + rest.box.height / 2.0;
        const double x_min = rest.box.x1() + 0.25 * deg;
        const double x_max = rest.box.x1() + 1.80 * deg;
        std::vector<std::size_t> matched;
        for (std::size_t index = 0; index < candidates.size(); ++index) {
            const staff::DotCandidate& candidate = candidates[index];
            if (candidate.used) {
                continue;
            }
            if (candidate.center_x < x_min || candidate.center_x > x_max) {
                continue;
            }
            if (std::abs(candidate.center_y - rest_center_y) > 0.80 * deg) {
                continue;
            }
            matched.push_back(index);
        }
        if (matched.empty()) {
            continue;
        }
        std::stable_sort(matched.begin(), matched.end(), [&](std::size_t left, std::size_t right) {
            return candidates[left].center_x < candidates[right].center_x;
        });
        const std::size_t take = std::min<std::size_t>(matched.size(), 2);
        for (std::size_t k = 0; k < take; ++k) {
            staff::DotCandidate& candidate = candidates[matched[k]];
            candidate.used = true;
            rest.dot_boxes.push_back(candidate.box);
            ++rest.dot_count;
        }
        rest.dotted = rest.dot_count > 0;
    }
}

} // namespace aiaomr::measure::detail::rest
