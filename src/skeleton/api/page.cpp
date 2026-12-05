#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 页级 system 收集：purify systems 优先、混合页/关开关回退旧整页检测，以及 purity 行线位
// 的 ±2 px 墨迹精修。编排在 build.cpp；本 TU 只产出该页的 ConsumedSystem 列表。

namespace aiaomr::skeleton::detail {

namespace {

// 精修半径：契约/计划要求“band 内 ±2 px 精修”，是几何口径而非可调阈值。
constexpr int kLinePolishRadiusPx = 2;
// 由近到远的搜索顺序：同墨量时优先保留离 purify 线位最近的行（确定性）。
constexpr std::array<int, 5> kLinePolishOffsets{0, -1, 1, -2, 2};

// 在 band 内对每条行线做 ±2 px 墨迹行精修；只改 rows[].lines，不改 band/index/deg。
// 行内没有墨迹（带内空白/裁剪异常）时保留 purify 线位并整次 build 记一次 warning。
void polish_purify_rows(detail::SystemCore& system, const common::Rect& band,
                        const common::Rect& content, const detail::Gray& gray, double cut,
                        std::vector<SkeletonWarning>& warnings, bool& warned) {
    const int x0 = std::max({content.x, band.x, 0});
    const int x1 = std::min({content.x1(), band.x1(), gray.width});
    const int y0 = std::clamp(band.y, 0, gray.height);
    const int y1 = std::clamp(band.y1(), 0, gray.height);
    bool all_ok = x1 > x0 && y1 > y0;
    for (SystemRow& row : system.rows) {
        for (float& line : row.lines) {
            const int center = static_cast<int>(std::lround(line));
            int best_y = center;
            int best_ink = -1;
            for (const int delta : kLinePolishOffsets) {
                const int y = center + delta;
                if (y < y0 || y >= y1) {
                    continue;
                }
                int ink = 0;
                for (int x = x0; x < x1; ++x) {
                    ink += gray.at(x, y) < cut ? 1 : 0;
                }
                if (ink > best_ink) {
                    best_ink = ink;
                    best_y = y;
                }
            }
            if (best_ink <= 0) {
                all_ok = false;
                continue;
            }
            line = static_cast<float>(best_y);
        }
    }
    if (!all_ok && !warned) {
        warnings.push_back(
            {"line_polish_failed", "system line polish found no ink row; purify lines kept", band});
        warned = true;
    }
}

// purify::ScoreSystem → skeleton 内部 SystemCore：band/deg/rows 直接用 purify 的结果，
// downstream（小节切分/header/号/计数）仍走 skeleton 现有逻辑，坐标是当前净化页。
ConsumedSystem consume_purify_system(const purify::ScoreSystem& score, int page_index,
                                     const common::Rect& content, const detail::Gray& gray,
                                     double cut, const SkeletonOptions& options,
                                     std::vector<SkeletonWarning>& warnings, bool& polish_warned) {
    ConsumedSystem consumed;
    consumed.from_purify = true;
    consumed.band = score.band;
    consumed.deg_estimated = score.deg_estimated;
    consumed.merged_from = score.merged_from;
    consumed.merge_confidence = score.merge_confidence;
    detail::SystemCore& core = consumed.core;
    core.page = page_index;
    core.top = score.band.y;
    core.bottom = score.band.y1();
    core.deg = score.deg;
    for (const purify::RowLine& row : score.rows) {
        SystemRow system_row;
        system_row.kind = row.kind;
        system_row.lines = row.lines;
        if (row.kind == RowKind::kStaff && core.staff_lines.empty()) {
            core.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && core.tab_lines.empty()) {
            core.tab_lines = row.lines;
        }
        core.rows.push_back(std::move(system_row));
    }
    if (options.polish_system_lines) {
        polish_purify_rows(core, score.band, content, gray, cut, warnings, polish_warned);
    }
    // 精修后 rows[].lines 可能与 purify 原线位差 1–2 px；SystemCore 的 staff_lines/tab_lines
    // 必须与 rows 同步（printed 号带/小节切分都用它），否则行结构内部不一致。
    core.staff_lines.clear();
    core.tab_lines.clear();
    for (const SystemRow& row : core.rows) {
        if (row.kind == RowKind::kStaff && core.staff_lines.empty()) {
            core.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && core.tab_lines.empty()) {
            core.tab_lines = row.lines;
        }
    }
    return consumed;
}

} // namespace

// 一页的 system 收集：purify systems 优先；混合页/关开关时回退旧整页检测。
std::vector<ConsumedSystem>
collect_page_systems(const purify::PurifiedPage& page, int page_index, const common::Rect& content,
                     const detail::Gray& gray, double cut, const SkeletonOptions& options,
                     bool any_purify_systems, bool& polish_warned, SkeletonResult& result) {
    std::vector<ConsumedSystem> systems;
    if (options.systems_from_purify && !page.systems.empty()) {
        systems.reserve(page.systems.size());
        bool layout_conflict_reported = false;
        for (const purify::ScoreSystem& score : page.systems) {
            if (!options.layout_rows.empty() && !layout_conflict_reported) {
                std::vector<RowKind> purified_kinds;
                purified_kinds.reserve(score.rows.size());
                for (const purify::RowLine& row : score.rows) {
                    purified_kinds.push_back(row.kind);
                }
                if (purified_kinds != options.layout_rows) {
                    add_warning(result, "layout_conflict",
                                "layout_rows != purify systems rows; purify wins", score.band);
                    layout_conflict_reported = true;
                }
            }
            systems.push_back(consume_purify_system(score, page_index, content, gray, cut, options,
                                                    result.warnings, polish_warned));
        }
        return systems;
    }
    if (options.systems_from_purify && any_purify_systems) {
        // 混合页：其它页有 purify systems、本页为空 → 该页回退旧检测并记诊断。
        add_warning(result, "skeleton_legacy_system_detect",
                    "page " + std::to_string(page_index + 1) +
                        " has no purify systems; legacy detection used",
                    std::nullopt);
    }
    std::vector<detail::SystemCore> legacy = detail::find_systems(
        gray, page_index, result.warnings, options.thresholds, options.layout_rows, cut);
    systems.reserve(legacy.size());
    for (detail::SystemCore& core : legacy) {
        ConsumedSystem consumed;
        consumed.band = common::Rect{content.x, core.top, content.width, core.bottom - core.top};
        consumed.core = std::move(core);
        systems.push_back(std::move(consumed));
    }
    return systems;
}

} // namespace aiaomr::skeleton::detail
