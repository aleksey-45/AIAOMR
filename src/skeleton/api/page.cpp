#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 系统收集：只消费 purify systems（缺 systems 的页显式 warning 并跳过，不回退整页行检测），
// 以及 purify 行线位的 ±2 px 墨迹精修。编排在 build.cpp；本 TU 产出 ConsumedSystem 列表。
// T2：像素来自 SystemRuntime（迁移期页路径=整页；系统路径=PurifiedSystem.frame 系统条），
// 坐标仍是虚拟 page 坐标。

namespace aiaomr::skeleton::detail {

namespace {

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
// downstream（小节切分/header/号/计数）仍走 skeleton 现有逻辑，坐标是虚拟 page 坐标。
ConsumedSystem consume_score_system(const purify::ScoreSystem& score, int page_index,
                                    const SystemRuntime& runtime, const SkeletonOptions& options,
                                    bool& polish_warned, SkeletonResult& result) {
    ConsumedSystem consumed;
    consumed.from_purify = true;
    consumed.shared_barlines = score.shared_barlines;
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
        // T13/T14 契约：ScoreSystem.rows 只应含 kept 行；防御性忽略误留的 kDrop。
        if (row.disposition == common::RowDisposition::kDrop) {
            continue;
        }
        consumed.row_crops.push_back(row.crop.value_or(purify::RowCrop{}));
        // T15 原始元数据：target 先保留显式 `*` 标记，由 targets.cpp 解析后覆盖为最终目标。
        system_row.track = row.track.value_or("");
        system_row.instrument = row.instrument;
        system_row.target = row.target;
        system_row.transpose_semitones = row.transpose_semitones;
        if (row.kind == RowKind::kStaff && core.staff_lines.empty()) {
            core.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && core.tab_lines.empty()) {
            core.tab_lines = row.lines;
        }
        core.rows.push_back(std::move(system_row));
    }
    if (options.polish_system_lines) {
        polish_purify_rows(core, score.band, runtime.content, runtime.gray, runtime.cut,
                           result.warnings, polish_warned);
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

// layout_rows 与 purify rows 不一致时每页只记一次（purify 为准）。
void warn_layout_conflict(const purify::ScoreSystem& score, const SkeletonOptions& options,
                          bool& reported, SkeletonResult& result) {
    if (options.layout_rows.empty() || reported) {
        return;
    }
    std::vector<RowKind> purified_kinds;
    purified_kinds.reserve(score.rows.size());
    for (const purify::RowLine& row : score.rows) {
        purified_kinds.push_back(row.kind);
    }
    if (purified_kinds != options.layout_rows) {
        add_warning(result, "layout_conflict", "layout_rows != purify systems rows; purify wins",
                    score.band);
        reported = true;
    }
}

} // namespace

// 一页的 system 收集（迁移期页路径）：只消费 purify systems；为空时该页跳过并显式警告
// （不猜、不回退）。
std::vector<ConsumedSystem> collect_page_systems(const purify::PurifiedPage& page, int page_index,
                                                 const SystemRuntime& runtime,
                                                 const SkeletonOptions& options,
                                                 bool& polish_warned, SkeletonResult& result) {
    std::vector<ConsumedSystem> systems;
    if (page.systems.empty()) {
        // 页面没有 purify systems（例如未开启系统行识别）：整页跳过并显式警告，不再回退
        // skeleton 的旧整页检测；整集全空时 build 的 no-system 错误会拼入这条根因。
        add_warning(result, "skeleton_systems_missing",
                    "page " + std::to_string(page_index) + " has no purify systems; page skipped",
                    runtime.content);
        return systems;
    }
    systems.reserve(page.systems.size());
    bool layout_conflict_reported = false;
    for (const purify::ScoreSystem& score : page.systems) {
        warn_layout_conflict(score, options, layout_conflict_reported, result);
        systems.push_back(
            consume_score_system(score, page_index, runtime, options, polish_warned, result));
    }
    return systems;
}

// 系统级收集（T2）：一个 PurifiedSystem 的问题定位到其所属虚拟页；不读 PurifiedPage 像素。
ConsumedSystem consume_purified_system(const purify::PurifiedSystem& item,
                                       const SystemRuntime& runtime, const SkeletonOptions& options,
                                       bool& polish_warned, int& layout_conflict_page,
                                       SkeletonResult& result) {
    bool reported = layout_conflict_page == runtime.page_index;
    warn_layout_conflict(item.system, options, reported, result);
    if (reported) {
        layout_conflict_page = runtime.page_index;
    }
    return consume_score_system(item.system, runtime.page_index, runtime, options, polish_warned,
                                result);
}

} // namespace aiaomr::skeleton::detail
