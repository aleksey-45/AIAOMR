#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace aiaomr::skeleton::detail {

// V 行模式页兜底：purify 行模式把跨帧合并行和普通行一样打包进页，但页缝处残留的视频 UI
// 横条会插进等距线组，使 legacy find_systems 的连续 5 连窗口整条失败（合并行丢失）。
// 这里在页内未被任何 system core 覆盖、且高度足够容纳一整行的空档里做容错行检测并把行
// 补回 systems。只在带跨帧合并证据（page.system_origins 非空）的行模式页上跑：P/S 与本来
// 有序的 V（旧拼接路径，无 origins）逐字节不变。
void recover_uncovered_rows(const PageRuntime& page, std::vector<ConsumedSystem>& systems,
                            const SkeletonOptions& options, SkeletonResult& result,
                            bool require_origin) {
    if (systems.empty() || (require_origin && page.page->system_origins.empty())) {
        return;
    }
    std::vector<std::pair<int, int>> intervals;
    intervals.reserve(systems.size());
    std::vector<double> heights;
    heights.reserve(systems.size());
    for (const ConsumedSystem& system : systems) {
        intervals.emplace_back(system.core.top, system.core.bottom);
        heights.push_back(static_cast<double>(system.core.bottom - system.core.top));
    }
    std::sort(intervals.begin(), intervals.end());
    std::sort(heights.begin(), heights.end());
    const double median_height = heights[heights.size() / 2];
    // min_gap = 0.7×band 中位高（内容量，随页面缩放）+ 8px 抗锯齿下限（AA floor）。
    const int min_gap = std::max(8, static_cast<int>(std::lround(0.7 * median_height)));
    std::vector<std::pair<int, int>> gaps;
    int cursor = page.content.y;
    for (const auto& [top, bottom] : intervals) {
        if (top > cursor) {
            gaps.emplace_back(cursor, top);
        }
        cursor = std::max(cursor, bottom);
    }
    if (page.content.y1() > cursor) {
        gaps.emplace_back(cursor, page.content.y1());
    }
    std::vector<detail::LineRun> runs;
    bool runs_ready = false;
    bool recovered = false;
    for (const auto& [gap_top, gap_bottom] : gaps) {
        if (gap_bottom - gap_top < min_gap) {
            continue;
        }
        // 只处理“跨帧合并证据落在空档里”的纵向空档：普通行间留白不需要兜底，避免噪声 warning。
        bool origin_backed = false;
        for (const purify::SystemOrigin& origin : page.page->system_origins) {
            const int overlap_top = std::max(gap_top, origin.band.y);
            const int overlap_bottom = std::min(gap_bottom, origin.band.y1());
            // 0.25×gap 是无量纲重叠比例（内容量），不随分辨率变。
            if (overlap_bottom - overlap_top >=
                static_cast<int>(std::lround(0.25 * (gap_bottom - gap_top)))) {
                origin_backed = true;
                break;
            }
        }
        if (require_origin && !origin_backed) {
            continue;
        }
        if (!runs_ready) {
            runs = detail::line_runs(page.gray, page.cut);
            runs_ready = true;
        }
        std::optional<detail::SystemCore> core = detail::detect_spurious_tolerant_row(
            page.gray, runs, page.page_index, gap_top, gap_bottom, page.cut, options.thresholds);
        const common::Rect gap_box{page.content.x, gap_top, page.content.width,
                                   gap_bottom - gap_top};
        if (!core.has_value()) {
            add_warning(result, "system_row_recovery_failed",
                        "row-mode page " + std::to_string(page.page_index + 1) + " band [" +
                            std::to_string(gap_top) + "," + std::to_string(gap_bottom) +
                            ") not covered by any system; tolerant row detection found no "
                            "staff+TAB",
                        gap_box);
            continue;
        }
        ConsumedSystem consumed;
        consumed.band =
            common::Rect{page.content.x, core->top, page.content.width, core->bottom - core->top};
        consumed.core = std::move(*core);
        for (const purify::SystemOrigin& origin : page.page->system_origins) {
            const int x0 = std::max(origin.band.x, consumed.band.x);
            const int y0 = std::max(origin.band.y, consumed.band.y);
            const int x1 = std::min(origin.band.x1(), consumed.band.x1());
            const int y1 = std::min(origin.band.y1(), consumed.band.y1());
            const int overlap = std::max(0, x1 - x0) * std::max(0, y1 - y0);
            if (origin.band.area() > 0 && static_cast<double>(overlap) / origin.band.area() > 0.5) {
                consumed.merged_from = origin.merged_from;
                consumed.merge_confidence = origin.merge_confidence;
                break;
            }
        }
        add_warning(result, "system_row_recovered",
                    "row-mode page " + std::to_string(page.page_index + 1) + " band [" +
                        std::to_string(gap_top) + "," + std::to_string(gap_bottom) +
                        ") not covered by detected systems; recovered row [" +
                        std::to_string(consumed.core.top) + "," +
                        std::to_string(consumed.core.bottom) +
                        ") deg=" + std::to_string(static_cast<int>(std::lround(consumed.core.deg))),
                    gap_box);
        systems.push_back(std::move(consumed));
        recovered = true;
    }
    if (recovered) {
        std::stable_sort(systems.begin(), systems.end(),
                         [](const ConsumedSystem& left, const ConsumedSystem& right) {
                             return left.core.top < right.core.top;
                         });
    }
}

} // namespace aiaomr::skeleton::detail
