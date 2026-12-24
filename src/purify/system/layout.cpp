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

// 契约 §3：只有 TAB 行时把弦距换算成“谱线间距”，系数固定 1.5。
constexpr double kTabLineGapToDeg = 1.5;
// deg 统一保留 1 位小数：dump 与跨层阈值都按它比较，避免浮点尾巴造成 diff。
constexpr double kDegRoundScale = 10.0;

bool block_matches(common::RowKind kind, std::size_t lines, const SystemLayoutParams& params) {
    const int count = static_cast<int>(lines);
    switch (kind) {
        case common::RowKind::kStaff:
            return count >= params.min_staff_lines && count <= params.max_staff_lines;
        case common::RowKind::kTab:
            return count >= params.min_tab_lines && count <= params.max_tab_lines;
        case common::RowKind::kNumber:
            // 号行没有线位，不消耗候选线块（否则会把真正的 staff/TAB 块挤掉）。
            return false;
    }
    return false;
}

// 检测器给的是按位置排好的“第一块 + 可选第二块”；布局按声明顺序在这两个块里配对。
std::vector<std::vector<int>> band_line_blocks(const SystemBand& band) {
    std::vector<std::vector<int>> blocks;
    if (!band.first_line_centers.empty()) {
        blocks.push_back(band.first_line_centers);
    }
    if (!band.second_line_centers.empty()) {
        blocks.push_back(band.second_line_centers);
    }
    return blocks;
}

RowLine make_row(common::RowKind kind, const std::vector<int>& centers) {
    RowLine row;
    row.kind = kind;
    row.lines.reserve(centers.size());
    for (const int center : centers) {
        row.lines.push_back(static_cast<float>(center));
    }
    return row;
}

struct DeclaredMatch {
    std::vector<RowLine> rows;
    std::vector<common::RowKind> missing_rows;
    std::vector<int> mark_rows;
    std::vector<int> dropped_blocks;   // 未被声明消费的候选块下标（0=第一块，1=第二块）
    int matched_line_rows{0};
};

DeclaredMatch match_declared_rows(const SystemBand& band,
                                  std::span<const common::RowKind> declared,
                                  const SystemLayoutParams& params) {
    const std::vector<std::vector<int>> blocks = band_line_blocks(band);
    std::vector<uint8_t> consumed(blocks.size(), 0);
    DeclaredMatch match;
    std::size_t cursor = 0;
    for (const common::RowKind kind : declared) {
        if (kind == common::RowKind::kNumber) {
            // 号行只占用 rows 的一个下标供 skeleton 定位号区：没有线位，也不消耗线块。
            match.mark_rows.push_back(static_cast<int>(match.rows.size()));
            RowLine row;
            row.kind = kind;
            match.rows.push_back(std::move(row));
            continue;
        }
        std::size_t found = blocks.size();
        for (std::size_t index = cursor; index < blocks.size(); ++index) {
            if (consumed[index] != 0) {
                continue;
            }
            if (block_matches(kind, blocks[index].size(), params)) {
                found = index;
                break;
            }
        }
        if (found == blocks.size()) {
            match.missing_rows.push_back(kind);
            continue;
        }
        consumed[found] = 1;
        cursor = found + 1;
        match.rows.push_back(make_row(kind, blocks[found]));
        ++match.matched_line_rows;
    }
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        if (consumed[index] == 0) {
            match.dropped_blocks.push_back(static_cast<int>(index));
        }
    }
    return match;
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
                                             int previous_band_y1,
                                             const SystemLayoutParams& params, bool& clipped) {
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
    const int top_extra = static_cast<int>(
        std::lround((params.mark_margin_deg + params.system_margin_deg) * deg));
    const int bottom_extra =
        static_cast<int>(std::lround(params.system_margin_deg * deg));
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

// 推断路径（声明为空）：按检测出的块槽给 rows——staff 槽→kStaff、TAB 槽→kTab。
// TAB-only 页只有 TAB 槽，rows=[kTab]，deg 由弦距换算（契约 §3）。
ScoreSystem inferred_system(const SystemBand& band) {
    ScoreSystem system;
    system.layout_inferred = true;
    if (!band.first_line_centers.empty()) {
        system.rows.push_back(make_row(common::RowKind::kStaff, band.first_line_centers));
    }
    if (!band.second_line_centers.empty()) {
        system.rows.push_back(make_row(common::RowKind::kTab, band.second_line_centers));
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

}  // namespace

std::vector<ScoreSystem> build_systems(const GrayImage& page,
                                       std::span<const common::RowKind> declared,
                                       const SystemLayoutParams& params,
                                       std::vector<PurifyWarning>& warnings) {
    std::vector<ScoreSystem> systems;
    SystemDetectParams detect_params = params.detect;
    // 布局跑在净化后的拼接页上（页高可到 ~4000 px），页高比例阈值会把 staff/TAB
    // 和相邻系统并块，所以改用按线距自适应的分组；同时不能沿用“半系统”过滤：
    // 拼接页上的短带是被帧边切掉的真系统，要按 clipped_* 保留，否则整条丢掉小节。
    detect_params.drop_half_bands = false;
    // 页底残区常只有一条短系统（如 staff_gallery 末行只占 58% 页宽），局部线距会因 gap
    // 计数不足把 TAB 块误判成 staff，整条带被丢；布局路径允许复用全页线距重试。
    detect_params.retry_short_bottom_band_with_page_spacing = true;
    // 声明行只有 staff 的纯 staff 页，页底短系统本来就没有 TAB 块；残区短带不能按“必须
    // 含 TAB”把它当页脚残线丢掉。声明含 TAB 或推断布局仍保持原来的 TAB 要求。
    detect_params.bottom_band_requires_tab =
        declared.empty() || std::any_of(declared.begin(), declared.end(), [](common::RowKind kind) {
            return kind == common::RowKind::kTab;
        });
    const std::vector<SystemBand> bands = detect_system_bands_by_spacing(page, detect_params);
    if (bands.empty()) {
        add_warning(warnings, "systems_not_found", "no system band detected on page");
        return systems;
    }
    const bool infer = declared.empty();
    if (infer) {
        add_warning(warnings, "rows_inferred",
                    "profile rows empty; layout inferred as staff+tab");
    }
    systems.reserve(bands.size());
    bool clipped = false;
    bool mismatch_reported = false;
    int previous_band_y1 = 0;
    for (const SystemBand& band : bands) {
        ScoreSystem system;
        if (infer) {
            system = inferred_system(band);
        } else {
            DeclaredMatch match = match_declared_rows(band, declared, params);
            if (match.matched_line_rows == 0) {
                // 严格按声明：一条 band 的线行全没匹配上就整条丢弃，不回退推断。
                add_warning(warnings, "declared_rows_not_found",
                            "band " + band_range(band) + " matched none of declared rows [" +
                                kinds_text(declared) + "]",
                            detected_band_rect(band, page.width));
                continue;
            }
            for (const int block : match.dropped_blocks) {
                add_warning(warnings, "undeclared_row_dropped",
                            "band " + band_range(band) + " block " + std::to_string(block) +
                                " dropped: its row is not declared",
                            detected_band_rect(band, page.width));
            }
            if (!match.missing_rows.empty() && !mismatch_reported) {
                // 缺行但仍有可用线块：保留 band，整页只报一次，避免逐带刷屏。
                add_warning(warnings, "declared_row_mismatch",
                            "declared rows not found on page: " + kinds_text(match.missing_rows),
                            detected_band_rect(band, page.width));
                mismatch_reported = true;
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
    if (clipped) {
        add_warning(warnings, "system_band_clipped",
                    "system band touches page edge; mark rows may be clipped");
    }
    return systems;
}

}  // namespace aiaomr::purify::detail
