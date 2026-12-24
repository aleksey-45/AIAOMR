#include "layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "../warnings.hpp"

namespace aiaomr::purify::detail {
namespace {

// 契约 §3：只有 TAB 行时弦距/1.5 换算成 deg；deg 保留 1 位（dump/跨层阈值按它比较）。
constexpr double kTabLineGapToDeg = 1.5;
constexpr double kDegRoundScale = 10.0;

// 检测块视图：类型 + 块内线中心（检测器总是填 blocks；TAB-only 带只有 kTab 块）。
struct BandBlock {
    common::RowKind kind{common::RowKind::kStaff};
    const std::vector<int>* centers{nullptr};
};

std::vector<BandBlock> band_blocks(const SystemBand& band) {
    std::vector<BandBlock> blocks;
    blocks.reserve(band.blocks.size());
    for (const SystemBandBlock& block : band.blocks) {
        blocks.push_back(BandBlock{block.kind, &block.centers});
    }
    return blocks;
}

// 行声明与块匹配：类型必须与检测块类型一致（块类型证据），线数仍落在该类型范围内。
bool block_matches_row(const BandBlock& block, common::RowKind kind,
                       const SystemLayoutParams& params) {
    if (block.kind != kind) {
        return false;
    }
    const int count = static_cast<int>(block.centers->size());
    switch (kind) {
    case common::RowKind::kStaff:
        return count >= params.min_staff_lines && count <= params.max_staff_lines;
    case common::RowKind::kTab:
        return count >= params.min_tab_lines && count <= params.max_tab_lines;
    case common::RowKind::kNumber:
        return false;
    }
    return false;
}

RowLine make_row(const common::RowSpec& spec, const std::vector<int>* centers) {
    RowLine row;
    row.kind = spec.kind;
    row.instrument = spec.instrument;
    row.track = spec.track;
    row.disposition = spec.disposition;
    row.target = spec.target;
    row.transpose_semitones = spec.transpose_semitones;
    if (centers != nullptr) {
        row.lines.reserve(centers->size());
        for (const int center : *centers) {
            row.lines.push_back(static_cast<float>(center));
        }
    }
    return row;
}

std::string kinds_text(std::span<const common::RowKind> kinds) {
    std::string text;
    for (const common::RowKind kind : kinds) {
        if (!text.empty()) {
            text += ",";
        }
        text += common::row_kind_name(kind);
    }
    return text;
}

struct RowMatch {
    std::vector<RowLine> rows;
    std::vector<common::RowKind> missing_rows;         // 声明顺序（含 kDrop）
    std::vector<common::RowKind> missing_kept_rows;    // kept 缺失 → declared_row_mismatch
    std::vector<common::RowKind> missing_dropped_rows; // ~ 缺失 → 仅 warning
    std::vector<int> mark_rows;
    std::vector<int> dropped_blocks;
    int matched_rows{0};
};

// 一个 pattern 对一个 band 的有序匹配：kNumber 不消耗块；其余行按类型+线数找首个未消费块
// （类型不符的块跳过成未声明块）；找不到的行进 missing_rows。
RowMatch match_pattern(const SystemBand& band, const common::SystemRowPattern& pattern,
                       const SystemLayoutParams& params) {
    const std::vector<BandBlock> blocks = band_blocks(band);
    std::vector<uint8_t> consumed(blocks.size(), 0);
    RowMatch match;
    std::size_t cursor = 0;
    for (const common::RowSpec& spec : pattern.rows) {
        if (spec.kind == common::RowKind::kNumber) {
            match.mark_rows.push_back(static_cast<int>(match.rows.size()));
            match.rows.push_back(make_row(spec, nullptr));
            continue;
        }
        std::size_t found = blocks.size();
        for (std::size_t index = cursor; index < blocks.size(); ++index) {
            if (consumed[index] == 0 && block_matches_row(blocks[index], spec.kind, params)) {
                found = index;
                break;
            }
        }
        if (found == blocks.size()) {
            match.missing_rows.push_back(spec.kind);
            if (spec.disposition == common::RowDisposition::kDrop) {
                match.missing_dropped_rows.push_back(spec.kind);
            } else {
                match.missing_kept_rows.push_back(spec.kind);
            }
            continue;
        }
        consumed[found] = 1;
        cursor = found + 1;
        match.rows.push_back(make_row(spec, blocks[found].centers));
        ++match.matched_rows;
    }
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        if (consumed[index] == 0) {
            match.dropped_blocks.push_back(static_cast<int>(index));
        }
    }
    return match;
}

struct PatternChoice {
    int index{-1}; // -1 = 没有任何 pattern 匹配到行
    RowMatch match;
};

// RowPlan → band：绑定优先；否则 full match（多个不同 rows → 歧义）；无 full 时取匹配最多、
// 缺 kept/~ 最少的候选（并列不同 rows → 歧义）；0 行匹配返回 index=-1。
common::Result<PatternChoice> choose_pattern(const SystemBand& band, const common::RowPlan& plan,
                                             int page_number, int system_number,
                                             const SystemLayoutParams& params) {
    const auto ambiguous = [&](const char* why, const std::vector<int>& candidates) {
        std::string list;
        for (const int index : candidates) {
            if (!list.empty()) {
                list += ",";
            }
            list += std::to_string(index);
        }
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "row plan ambiguous at page " + std::to_string(page_number) +
                                      " system " + std::to_string(system_number) +
                                      ": unbound patterns [" + list + "] " + why +
                                      "; bind them with @page.system or use identical row specs");
    };
    for (std::size_t index = 0; index < plan.patterns.size(); ++index) {
        const common::SystemRowPattern& pattern = plan.patterns[index];
        if (pattern.binding.has_value() && pattern.binding->page == page_number &&
            pattern.binding->system == system_number) {
            return PatternChoice{static_cast<int>(index), match_pattern(band, pattern, params)};
        }
    }
    std::vector<int> full;
    int best = -1;
    RowMatch best_match;
    std::vector<int> tied;
    const auto better = [](const RowMatch& a, const RowMatch& b) {
        if (a.matched_rows != b.matched_rows) {
            return a.matched_rows > b.matched_rows;
        }
        if (a.missing_kept_rows.size() != b.missing_kept_rows.size()) {
            return a.missing_kept_rows.size() < b.missing_kept_rows.size();
        }
        return a.missing_dropped_rows.size() < b.missing_dropped_rows.size();
    };
    for (std::size_t index = 0; index < plan.patterns.size(); ++index) {
        const common::SystemRowPattern& pattern = plan.patterns[index];
        if (pattern.binding.has_value()) {
            continue;
        }
        RowMatch match = match_pattern(band, pattern, params);
        if (match.missing_rows.empty() && match.dropped_blocks.empty()) {
            full.push_back(static_cast<int>(index));
        } else if (match.matched_rows > 0 && (best < 0 || better(match, best_match))) {
            best = static_cast<int>(index);
            best_match = std::move(match);
            tied.assign(1, best);
        } else if (best >= 0 && match.matched_rows > 0 && !better(best_match, match)) {
            tied.push_back(static_cast<int>(index));
        }
    }
    if (!full.empty()) {
        for (std::size_t index = 1; index < full.size(); ++index) {
            if (plan.patterns[full.front()].rows != plan.patterns[full[index]].rows) {
                return ambiguous("match the detected block sequence", full);
            }
        }
        return PatternChoice{full.front(),
                             match_pattern(band, plan.patterns[full.front()], params)};
    }
    if (best < 0) {
        return PatternChoice{};
    }
    for (const int index : tied) {
        if (plan.patterns[best].rows != plan.patterns[index].rows) {
            return ambiguous("match the detected block sequence equally well", tied);
        }
    }
    return PatternChoice{best, std::move(best_match)};
}

// 无 TAB 页分组提示 K：绑定到本页的纯 staff pattern 优先；否则所有 pattern 都无 TAB 且 staff
// 数相同才给 K；有 TAB 行或 K 不一致 → 0（走 TAB 锚点/间距）。
int grouping_staff_rows(const common::RowPlan& plan, int page_number) {
    std::vector<int> bound;
    std::vector<int> all;
    bool all_staff_only = true;
    for (const common::SystemRowPattern& pattern : plan.patterns) {
        int staff = 0;
        bool has_tab = false;
        for (const common::RowSpec& row : pattern.rows) {
            has_tab = has_tab || row.kind == common::RowKind::kTab;
            staff += row.kind == common::RowKind::kStaff ? 1 : 0;
        }
        if (has_tab) {
            all_staff_only = false;
        } else if (pattern.binding.has_value()) {
            if (pattern.binding->page == page_number) {
                bound.push_back(staff);
            }
        } else {
            all.push_back(staff);
        }
    }
    if (bound.empty() && !all_staff_only) {
        return 0;
    }
    const std::vector<int>& values = bound.empty() ? all : bound;
    if (values.empty() || values.front() <= 0) {
        return 0;
    }
    const bool same = std::all_of(values.begin(), values.end(),
                                  [&values](int value) { return value == values.front(); });
    return same ? values.front() : 0;
}

double median_line_gap(const std::vector<float>& lines) {
    if (lines.size() < 2) {
        return 0.0;
    }
    std::vector<double> gaps;
    gaps.reserve(lines.size() - 1);
    for (std::size_t index = 1; index < lines.size(); ++index) {
        gaps.push_back(static_cast<double>(lines[index]) - static_cast<double>(lines[index - 1]));
    }
    std::sort(gaps.begin(), gaps.end());
    const std::size_t middle = gaps.size() / 2;
    if (gaps.size() % 2 == 1) {
        return gaps[middle];
    }
    return (gaps[middle - 1] + gaps[middle]) / 2.0;
}

// 契约 §3：有 staff 行取首条 staff 行的线距中位数；只有 TAB 行时按弦距换算并置 estimated。
double system_deg(const std::vector<RowLine>& rows, bool& estimated) {
    for (const RowLine& row : rows) {
        if (row.kind == common::RowKind::kStaff) {
            return std::round(median_line_gap(row.lines) * kDegRoundScale) / kDegRoundScale;
        }
    }
    for (const RowLine& row : rows) {
        if (row.kind == common::RowKind::kTab) {
            estimated = true;
            const double gap = median_line_gap(row.lines);
            return std::round(gap / kTabLineGapToDeg * kDegRoundScale) / kDegRoundScale;
        }
    }
    return 0.0;
}

// 由 rows 的线位算 core/deg/band；返回 nullopt 表示这条带没有可用几何（按过短丢弃）。
std::optional<ScoreSystem> finalize_geometry(const GrayImage& page, ScoreSystem system,
                                             int previous_band_y1, const SystemLayoutParams& params,
                                             bool& clipped) {
    bool has_line = false;
    int min_y = 0;
    int max_y = 0;
    for (const RowLine& row : system.rows) {
        for (const float line : row.lines) {
            const int y = static_cast<int>(std::lround(line));
            if (!has_line) {
                min_y = y;
                max_y = y;
                has_line = true;
            } else {
                min_y = std::min(min_y, y);
                max_y = std::max(max_y, y);
            }
        }
    }
    if (!has_line) {
        return std::nullopt;
    }
    const int core_y0 = std::clamp(min_y - params.core_pad_px, 0, page.height);
    const int core_y1 = std::clamp(max_y + params.core_pad_px, 0, page.height);
    if (core_y0 >= core_y1) {
        return std::nullopt;
    }
    bool estimated = false;
    const double deg = system_deg(system.rows, estimated);
    if (!(deg > 0.0)) {
        return std::nullopt;
    }
    const int top_extra =
        static_cast<int>(std::lround((params.mark_margin_deg + params.system_margin_deg) * deg));
    const int bottom_extra = static_cast<int>(std::lround(params.system_margin_deg * deg));
    // 同一页相邻 band 不得重叠：被上一个带压住时下移，但 core 不动。
    const int band_y0 = std::max({0, core_y0 - top_extra, previous_band_y1});
    const int band_y1 = std::min(page.height, core_y1 + bottom_extra);
    if (band_y0 >= band_y1) {
        return std::nullopt;
    }
    system.core = common::Rect{0, core_y0, page.width, core_y1 - core_y0};
    system.band = common::Rect{0, band_y0, page.width, band_y1 - band_y0};
    system.deg = static_cast<float>(deg);
    system.deg_estimated = estimated;
    system.clipped_top = band_y0 == 0;
    system.clipped_bottom = band_y1 == page.height;
    clipped = clipped || system.clipped_top || system.clipped_bottom;
    return system;
}

// 推断路径（plan 为空）：按检测块类型给 rows——N 个 staff 块→N 个 kStaff，TAB 块→kTab；
// TAB-only 页 rows=[kTab]，deg 由弦距换算（契约 §3）。
ScoreSystem inferred_system(const SystemBand& band) {
    ScoreSystem system;
    system.layout_inferred = true;
    const auto add = [&system](common::RowKind kind, const std::vector<int>& centers) {
        common::RowSpec spec;
        spec.kind = kind;
        system.rows.push_back(make_row(spec, &centers));
    };
    if (!band.blocks.empty()) {
        for (const SystemBandBlock& block : band.blocks) {
            add(block.kind, block.centers);
        }
        return system;
    }
    if (!band.first_line_centers.empty()) {
        add(common::RowKind::kStaff, band.first_line_centers);
    }
    if (!band.second_line_centers.empty()) {
        add(common::RowKind::kTab, band.second_line_centers);
    }
    return system;
}

std::optional<common::Rect> detected_band_rect(const SystemBand& band, int page_width) {
    const int height = band.y1 - band.y0;
    if (height <= 0 || page_width <= 0) {
        return std::nullopt;
    }
    return common::Rect{0, band.y0, page_width, height};
}

std::string band_range(const SystemBand& band) {
    return "[" + std::to_string(band.y0) + "," + std::to_string(band.y1) + ")";
}

} // namespace

common::Result<std::vector<ScoreSystem>>
build_systems(const GrayImage& page, const common::RowPlan& plan, const SystemLayoutParams& params,
              std::vector<PurifyWarning>& warnings, int page_index) {
    std::vector<ScoreSystem> systems;
    SystemDetectParams detect_params = params.detect;
    // 拼接页按线距自适应分组；短带按 clipped_* 保留（不能沿用“半系统”过滤，否则丢小节）。
    detect_params.drop_half_bands = false;
    // 页底残区只有一条短系统时局部线距可能失准，允许复用全页线距重试。
    detect_params.retry_short_bottom_band_with_page_spacing = true;
    const int page_number = page_index + 1;
    const int grouping_k = grouping_staff_rows(plan, page_number);
    detect_params.declared_staff_rows = grouping_k;
    // 纯 staff 声明页的页底短系统本来就没有 TAB 块；残区短带不能按“必须含 TAB”把它当
    // 页脚残线丢掉。含 TAB 的 pattern 或推断布局仍保持原来的 TAB 要求。
    detect_params.bottom_band_requires_tab =
        plan.patterns.empty() ||
        std::any_of(plan.patterns.begin(), plan.patterns.end(),
                    [](const common::SystemRowPattern& pattern) {
                        return std::any_of(pattern.rows.begin(), pattern.rows.end(),
                                           [](const common::RowSpec& row) {
                                               return row.kind == common::RowKind::kTab;
                                           });
                    });
    const std::vector<SystemBand> bands = detect_system_bands_by_spacing(page, detect_params);
    if (bands.empty()) {
        add_warning(warnings, "systems_not_found", "no system band detected on page");
        return systems;
    }
    if (grouping_k > 0) {
        // 纯 staff 声明不能整除页内 staff 块数 → 间距分组 + 显式歧义，不静默硬切。
        bool page_has_tab = false;
        int staff_blocks = 0;
        for (const SystemBand& band : bands) {
            for (const SystemBandBlock& block : band.blocks) {
                if (block.kind == common::RowKind::kTab) {
                    page_has_tab = true;
                } else if (block.kind == common::RowKind::kStaff) {
                    ++staff_blocks;
                }
            }
        }
        if (!page_has_tab && staff_blocks > 0 && staff_blocks % grouping_k != 0) {
            add_warning(warnings, "no_tab_row_grouping_ambiguous",
                        "declared " + std::to_string(grouping_k) +
                            " staff rows per system do not divide " + std::to_string(staff_blocks) +
                            " detected staff blocks; grouped by spacing");
        }
    }
    const bool infer = plan.patterns.empty();
    if (infer) {
        add_warning(warnings, "rows_inferred", "profile rows empty; layout inferred as staff+tab");
    }
    systems.reserve(bands.size());
    bool clipped = false;
    bool mismatch_reported = false;
    int previous_band_y1 = 0;
    int system_number = 0;
    for (const SystemBand& band : bands) {
        ++system_number;
        ScoreSystem system;
        if (infer) {
            system = inferred_system(band);
        } else {
            auto choice = choose_pattern(band, plan, page_number, system_number, params);
            if (!choice) {
                return choice.error();
            }
            PatternChoice& selected = choice.value();
            RowMatch& match = selected.match;
            if (selected.index < 0 || match.matched_rows == 0) {
                add_warning(warnings, "declared_rows_not_found",
                            "band " + band_range(band) +
                                " matched none of the declared row patterns",
                            detected_band_rect(band, page.width));
                continue;
            }
            for (const int block : match.dropped_blocks) {
                add_warning(warnings, "undeclared_row_dropped",
                            "band " + band_range(band) + " block " + std::to_string(block) +
                                " dropped: its row is not declared",
                            detected_band_rect(band, page.width));
            }
            if (!match.missing_kept_rows.empty() && !mismatch_reported) {
                // 缺行但仍有可用线块：保留 band，kept 缺行整页只报一次，避免逐带刷屏。
                add_warning(warnings, "declared_row_mismatch",
                            "declared rows not found on page: " +
                                kinds_text(match.missing_kept_rows),
                            detected_band_rect(band, page.width));
                mismatch_reported = true;
            }
            if (!match.missing_dropped_rows.empty()) {
                // ~ 行只是布局提示：缺失只 warning，不算 declared_row_mismatch。
                add_warning(warnings, "dropped_row_missing",
                            "band " + band_range(band) + " optional ~ row(s) not found: " +
                                kinds_text(match.missing_dropped_rows),
                            detected_band_rect(band, page.width));
            }
            system.rows = std::move(match.rows);
            system.missing_rows = std::move(match.missing_rows);
            system.mark_rows = std::move(match.mark_rows);
        }
        auto measured =
            finalize_geometry(page, std::move(system), previous_band_y1, params, clipped);
        if (!measured) {
            add_warning(warnings, "system_band_too_short",
                        "band " + band_range(band) + " has no usable line spacing; dropped",
                        detected_band_rect(band, page.width));
            continue;
        }
        previous_band_y1 = measured->band.y1();
        systems.push_back(std::move(*measured));
    }
    if (!infer) {
        for (const common::SystemRowPattern& pattern : plan.patterns) {
            if (pattern.binding.has_value() && pattern.binding->page == page_number &&
                pattern.binding->system > static_cast<int>(bands.size())) {
                add_warning(warnings, "row_plan_binding_missing",
                            "bound row pattern @" + std::to_string(page_number) + "." +
                                std::to_string(pattern.binding->system) +
                                " has no detected system (page has " +
                                std::to_string(bands.size()) + " band(s))");
            }
        }
    }
    if (clipped) {
        add_warning(warnings, "system_band_clipped",
                    "system band touches page edge; mark rows may be clipped");
    }
    return systems;
}

} // namespace aiaomr::purify::detail
