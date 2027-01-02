#include "../internal/image.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include "meta_internal.hpp"
#include "../system/common.hpp"

namespace aiaomr::skeleton::detail {
namespace {

// T02 soft 银行给一个候选框打分：模板按 deg 锁定物理尺寸，候选框只提供字形中心；
// 观测 ink = 1 - gray/255（与 T01 alpha 同极性），谱线按逐像素纯线 mask 从加权 ZNCC 中
// 排除（只擦被判定为纯线的像素，字形笔画保留）；不再把 soft 原型拉伸到候选框 w×h。
void score_clef_candidate(ClefCandidate& candidate, const Gray& gray, double cut,
                          const std::vector<float>& lines, double deg) {
    using common::glyph_match::BinaryImageView;
    using common::glyph_match::FloatImageView;
    using common::glyph_match::SoftTemplate;
    if (candidate.box.width <= 0 || candidate.box.height <= 0) {
        return;
    }
    const std::span<const SoftTemplate> bank =
        common::glyph_match::clef_acc_soft_prototypes_for_deg(deg);
    if (bank.empty()) {
        return;
    }
    const double center_x = candidate.box.x + candidate.box.width / 2.0;
    const double center_y = candidate.box.y + candidate.box.height / 2.0;
    for (int slot = 0; slot < 2; ++slot) {
        const auto kind = common::glyph_match::kClefCandidateKinds[static_cast<std::size_t>(slot)];
        const int begin = common::glyph_templates::clef_acc_kind_begin(kind);
        const int count = common::glyph_templates::clef_acc_kind_count(kind);
        bool have = false;
        double best = 0.0;
        int best_prototype = -1;
        for (int offset = 0; offset < count; ++offset) {
            const int index = begin + offset;
            const SoftTemplate& templ = bank[static_cast<std::size_t>(index)];
            if (templ.empty() || templ.width > gray.width || templ.height > gray.height) {
                continue;
            }
            const int tx = std::clamp(static_cast<int>(std::lround(center_x - templ.width / 2.0)),
                                      0, gray.width - templ.width);
            const int ty = std::clamp(static_cast<int>(std::lround(center_y - templ.height / 2.0)),
                                      0, gray.height - templ.height);
            const std::size_t pixels =
                static_cast<std::size_t>(templ.width) * static_cast<std::size_t>(templ.height);
            std::vector<float> ink(pixels);
            for (int row = 0; row < templ.height; ++row) {
                for (int column = 0; column < templ.width; ++column) {
                    ink[static_cast<std::size_t>(row) * templ.width + column] =
                        1.0f - static_cast<float>(gray.at(tx + column, ty + row)) / 255.0f;
                }
            }
            const std::vector<LineInkSpan> line_spans =
                line_ink_geometry_spans(gray, cut, tx, tx + templ.width, lines);
            // 谱线行整行排除：实际上下沿 + 线中心两侧 0.2 线距（T02 打分 mask 只需排除
            // 线带抗锯齿边；不是擦除半径/判定阈值）。与纯线像素擦除的 after 图像配合时，
            // 若 mask 过窄，残留线墨会压低碳模板分数（Hello guitar treble-8 被误拒）。
            std::vector<std::uint8_t> row_mask(pixels, 0);
            const auto mark_row = [&](int abs_y) {
                const int row = abs_y - ty;
                if (row < 0 || row >= templ.height) {
                    return;
                }
                std::fill(row_mask.begin() + static_cast<std::size_t>(row) * templ.width,
                          row_mask.begin() + static_cast<std::size_t>(row + 1) * templ.width, 1);
            };
            for (const LineInkSpan& span : line_spans) {
                if (!span.valid()) {
                    continue;
                }
                for (int abs_y = span.top; abs_y <= span.bottom; ++abs_y) {
                    mark_row(abs_y);
                }
            }
            const double line_gap = row_median_deg(lines, deg);
            const int line_radius = std::max(1, static_cast<int>(std::lround(line_gap * 0.2)));
            for (const float line_y : lines) {
                const int center = static_cast<int>(std::lround(line_y));
                for (int abs_y = center - line_radius; abs_y <= center + line_radius; ++abs_y) {
                    mark_row(abs_y);
                }
            }
            const FloatImageView ink_view =
                common::glyph_match::float_view(ink, templ.width, templ.height);
            const BinaryImageView mask_view =
                common::glyph_match::binary_view(row_mask, templ.width, templ.height);
            const FloatImageView templ_view{templ.alpha.data(), templ.width, templ.height,
                                            templ.width};
            const double ncc =
                common::glyph_match::weighted_zncc(ink_view, templ_view, {}, &mask_view, 0.0);
            if (!have || ncc > best) {
                have = true;
                best = ncc;
                best_prototype = index;
            }
        }
        if (!have) {
            continue;
        }
        candidate.kind_scores[static_cast<std::size_t>(slot)] = best;
        candidate.kind_prototypes[static_cast<std::size_t>(slot)] = best_prototype;
        if (candidate.top_kind < 0 || best > candidate.score) {
            if (candidate.top_kind >= 0) {
                candidate.second_score = candidate.score;
            }
            candidate.top_kind = slot;
            candidate.prototype = best_prototype;
            candidate.score = best;
        } else if (best > candidate.second_score) {
            candidate.second_score = best;
        }
    }
    if (candidate.top_kind >= 0) {
        candidate.margin = candidate.score - candidate.second_score;
    }
}

} // namespace

// header 字形搜索窗宽：header_window_deg 与「页剩余宽度 × header_region_ratio」取小，
// 防止窄系统把正文内容并进 header 搜索窗（默认 0.45 在现行页面尺度上不触发）。
int header_window_px(const Gray& gray, int x_left, double deg,
                     const SkeletonThresholds& thresholds) {
    const double by_deg = thresholds.header.window_deg * deg;
    const double by_region =
        thresholds.header.region_ratio * static_cast<double>(std::max(0, gray.width - x_left));
    return std::max(0, static_cast<int>(std::lround(std::min(by_deg, by_region))));
}

double row_median_deg(const std::vector<float>& lines, double fallback) {
    if (lines.size() < 2) {
        return fallback;
    }
    std::vector<double> gaps;
    gaps.reserve(lines.size() - 1);
    for (std::size_t index = 1; index < lines.size(); ++index) {
        gaps.push_back(static_cast<double>(lines[index]) - static_cast<double>(lines[index - 1]));
    }
    std::sort(gaps.begin(), gaps.end());
    const std::size_t middle = gaps.size() / 2;
    const double median =
        gaps.size() % 2 == 1 ? gaps[middle] : (gaps[middle - 1] + gaps[middle]) / 2.0;
    if (!(median > 0.0)) {
        return fallback;
    }
    return std::round(median * 10.0) / 10.0;
}

namespace {

// 高谱号带里按 x 区间重叠把擦线后的字形碎片聚成谱号候选。不能再用整带的列投影
// run：system 左上印的小节号会和谱号共享列区间（被连成 3.32×8.44deg），把真谱号
// 挤出 clef 几何门；连通域碎片（谱线擦除把它切成上下几段）按 x 重叠串起来才是
// 完整谱号 bbox（实测 system1/2 都是 2.53×7.03deg）。
struct ClefCandidateBox {
    int x0{0};
    int y0{0};
    int x1{0};
    int y1{0};
};

std::vector<ClefCandidateBox>
clef_component_clusters(const std::vector<GlyphComponent>& components) {
    std::vector<ClefCandidateBox> clusters;
    std::vector<bool> used(components.size(), false);
    for (std::size_t start = 0; start < components.size(); ++start) {
        if (used[start]) {
            continue;
        }
        ClefCandidateBox cluster{components[start].x, components[start].y,
                                 components[start].x + components[start].width,
                                 components[start].y + components[start].height};
        used[start] = true;
        std::vector<std::size_t> pending{start};
        while (!pending.empty()) {
            const GlyphComponent& current = components[pending.back()];
            pending.pop_back();
            for (std::size_t other = 0; other < components.size(); ++other) {
                if (used[other]) {
                    continue;
                }
                const GlyphComponent& candidate = components[other];
                const int overlap = std::min(cluster.x1, candidate.x + candidate.width) -
                                    std::max(cluster.x0, candidate.x);
                const int narrower = std::min(cluster.x1 - cluster.x0, candidate.width);
                // 真谱号被擦线切出的碎片在 x 上互相覆盖 ≥ 较窄者一半；印刷小节号只是
                // 擦到谱号列区间 1px 边（第3系统 9/clef 实测 overlap=1 of 18），不能算同组。
                if (overlap > 0 && overlap * 2 >= narrower) {
                    used[other] = true;
                    pending.push_back(other);
                    cluster.x0 = std::min(cluster.x0, candidate.x);
                    cluster.x1 = std::max(cluster.x1, candidate.x + candidate.width);
                    cluster.y0 = std::min(cluster.y0, candidate.y);
                    cluster.y1 = std::max(cluster.y1, candidate.y + candidate.height);
                }
            }
        }
        clusters.push_back(cluster);
    }
    return clusters;
}

} // namespace

std::optional<ClefCandidate> detect_clef_in_high_band(const Gray& gray, double cut, int x0, int x1,
                                                      const std::vector<float>& lines, double deg,
                                                      const SkeletonThresholds& thresholds) {
    if (gray.empty() || deg <= 0.0 || lines.size() < 2 || x1 <= x0) {
        return std::nullopt;
    }
    const double staff_mid =
        (static_cast<double>(lines.front()) + static_cast<double>(lines.back())) / 2.0;
    const double half =
        (thresholds.header.clef_max_height_deg / 2.0 + thresholds.header.band_pad_deg) * deg;
    const int y0 = static_cast<int>(std::lround(staff_mid - half));
    const int y1 = static_cast<int>(std::lround(staff_mid + half)) + 1;
    const InkBand band = ink_band(gray, cut, x0, y0, x1, y1, lines);
    if (band.empty()) {
        return std::nullopt;
    }
    std::vector<GlyphComponent> components = glyph_components(band);
    // 高谱号带比 ordinary header 带高（要找伸出谱表的 gClef），会顺带收进谱号上方
    // 印的小节号。完全落在谱表上方 band_pad 之外的独立连通域不可能是谱号本体；
    // 先剔除，避免它被 x-overlap 聚类粘进谱号 bbox（system4 的“9”实测如此）。
    const int above_staff_limit =
        static_cast<int>(std::lround(lines.front() - thresholds.header.band_pad_deg * deg));
    components.erase(std::remove_if(components.begin(), components.end(),
                                    [&band, above_staff_limit](const GlyphComponent& component) {
                                        return band.origin_y + component.y + component.height <
                                               above_staff_limit;
                                    }),
                     components.end());
    std::optional<ClefCandidate> best;
    for (const ClefCandidateBox& cluster : clef_component_clusters(components)) {
        const int width = cluster.x1 - cluster.x0;
        const int height = cluster.y1 - cluster.y0;
        const double width_deg = static_cast<double>(width) / deg;
        const double height_deg = static_cast<double>(height) / deg;
        if (width_deg < thresholds.header.clef_min_width_deg ||
            width_deg > thresholds.header.clef_max_width_deg ||
            height_deg < thresholds.header.clef_min_height_deg) {
            continue;
        }
        ClefCandidate candidate;
        candidate.box =
            common::Rect{band.origin_x + cluster.x0, band.origin_y + cluster.y0, width, height};
        score_clef_candidate(candidate, gray, cut, lines, deg);
        if (!best.has_value() || candidate.score > best->score ||
            (candidate.score == best->score && clef_match_is_treble(candidate, thresholds) &&
             !clef_match_is_treble(*best, thresholds))) {
            best = candidate;
        }
    }
    return best;
}

bool clef_match_is_treble(const ClefCandidate& candidate, const SkeletonThresholds& thresholds) {
    return candidate.top_kind ==
               static_cast<int>(common::glyph_templates::ClefAccKind::kTrebleClef) &&
           candidate.score >= thresholds.header.clef_match_accept &&
           candidate.margin >= thresholds.header.clef_match_min_margin;
}

int staff_left_edge(const Gray& gray, double cut, const std::vector<float>& staff_lines,
                    int min_run_px) {
    if (staff_lines.empty()) {
        return 0;
    }
    const int row =
        std::clamp(static_cast<int>(std::lround(staff_lines.front())), 0, gray.height - 1);
    // 谱线行上找“第一条长横线”的起点：页面边框/括号/谱号都是短 run，
    // 只认连续（允许 ≤2px 断口）≥ min_run_px 的横线，避免把 x=0 的页面边框当谱线起点。
    int run_start = -1;
    int run_len = 0;
    int gap = 0;
    for (int x = 0; x < gray.width; ++x) {
        bool dark = false;
        for (int delta = -1; delta <= 1 && !dark; ++delta) {
            const int y = std::clamp(row + delta, 0, gray.height - 1);
            dark = static_cast<double>(gray.at(x, y)) < cut;
        }
        if (dark) {
            if (run_start < 0) {
                run_start = x;
            }
            ++run_len;
            gap = 0;
            continue;
        }
        if (run_start < 0) {
            continue;
        }
        if (++gap <= 2) {
            continue;
        }
        if (run_len >= min_run_px) {
            return run_start;
        }
        run_start = -1;
        run_len = 0;
        gap = 0;
    }
    if (run_start >= 0 && run_len >= min_run_px) {
        return run_start;
    }
    return 0;
}

// 旧 headers.py::find_header_x1 的墨块并串法：从系统左边线开始，块间水平间隙
// <= thresholds.header.join_gap_deg 就并进 header 字形串，返回串右缘 + pad。作为角色法的兜底。
int fallback_header_right(const Gray& gray, double cut, int x_left, double staff_top,
                          double staff_bottom, double deg, const std::vector<float>& staff_lines,
                          const SkeletonThresholds& thresholds, bool loose_start,
                          double band_pad_deg, double window_deg) {
    if (deg <= 0.0) {
        return -1;
    }
    const int y0 = static_cast<int>(std::lround(staff_top - band_pad_deg * deg));
    const int y1 = static_cast<int>(std::lround(staff_bottom + band_pad_deg * deg)) + 1;
    const int x1 = std::min(gray.width, x_left + static_cast<int>(std::lround(window_deg * deg)));
    const InkBand band = ink_band(gray, cut, x_left, y0, x1, y1, staff_lines);
    if (band.empty()) {
        return -1;
    }
    const double min_area = thresholds.header.block_min_area_deg2 * deg * deg;
    std::vector<GlyphComponent> blocks;
    for (const GlyphComponent& component : glyph_components(band)) {
        if (static_cast<double>(component.area) < min_area) {
            continue;
        }
        // 被搜索窗右缘截断的块右缘不可信：它是窗口后的内容字形，不算 header 串。
        if (component.x + component.width >= band.width - 1) {
            continue;
        }
        blocks.push_back(component);
    }
    if (blocks.empty()) {
        return -1;
    }
    std::sort(blocks.begin(), blocks.end(),
              [](const GlyphComponent& a, const GlyphComponent& b) { return a.x < b.x; });
    const double start_gap = thresholds.header.start_gap_deg * deg;
    const GlyphComponent* start = nullptr;
    for (const GlyphComponent& block : blocks) {
        if (static_cast<double>(block.x) <= start_gap) {
            start = &block;
            break;
        }
    }
    if (start == nullptr) {
        // V 视频帧的左侧可能被 UI 水印/遮罩挡住，导致 x_left 附近没有墨迹块：
        // 宽松模式直接以第一个墨迹块作为 header 串起点（随后 crop 会按空白列吸附，不会切内容）。
        if (loose_start && !blocks.empty()) {
            start = &blocks.front();
        } else {
            return -1;
        }
    }
    const double join_gap = thresholds.header.join_gap_deg * deg;
    int right = start->x + start->width;
    for (const GlyphComponent& block : blocks) {
        if (block.x <= right) {
            right = std::max(right, block.x + block.width);
            continue;
        }
        if (static_cast<double>(block.x - right) <= join_gap) {
            right = std::max(right, block.x + block.width);
            continue;
        }
        break;
    }
    return x_left + right + static_cast<int>(std::lround(thresholds.header.end_pad_deg * deg));
}

std::vector<HeaderItem> header_items(const InkBand& band, int staff_middle_y, double deg,
                                     int strict_from_x, bool refine) {
    std::vector<HeaderItem> items;
    const int middle = staff_middle_y - band.origin_y;
    // 字形纵向范围忽略孤立 1–3px 的抗锯齿残行：谱线 halo 行会把 key 字形抬高 1–2deg，
    // 让 key 误落入拍号几何带（如 C♯ raw 3.79deg → 被当 time glyph 截断 key 链）。
    // 0.2deg 是相对量（≈4px@deg20），不是绝对 px 判定。
    const int min_glyph_run = std::max(2, static_cast<int>(std::lround(0.2 * deg)));
    for (const ColumnRun& run : column_runs(band, 2, strict_from_x)) {
        HeaderItem item;
        item.run = run;
        item.abs_x0 = band.origin_x + run.x0;
        item.abs_x1 = band.origin_x + run.x1;
        bool above = false;
        bool below = false;
        int first_kept = -1;
        int last_kept = -1;
        int current_top = -1;
        for (int row = 0; row <= band.height; ++row) {
            bool any = false;
            if (row < band.height) {
                for (int column = run.x0; column <= run.x1; ++column) {
                    if (band.at_without_line_rows(column, row) != 0) {
                        any = true;
                        break;
                    }
                }
            }
            if (any) {
                if (current_top < 0) {
                    current_top = row;
                }
            } else if (current_top >= 0) {
                if (row - current_top >= min_glyph_run) {
                    if (first_kept < 0) {
                        first_kept = current_top;
                    }
                    last_kept = row - 1;
                    if (current_top < middle) {
                        above = true;
                    }
                    if (row - 1 > middle) {
                        below = true;
                    }
                }
                current_top = -1;
            }
        }
        if (first_kept < 0) {
            first_kept = run.top;
            last_kept = run.bottom;
            above = run.top < middle;
            below = run.bottom > middle;
        }
        item.glyph_top = first_kept;
        item.glyph_bottom = last_kept;
        item.split = above && below;
        // run.top/bottom 取 bits（含与字形相交、未被擦掉的线像素）的最长连续段，即字形本身
        // 的纵向范围；远处谱线 halo 残行（如 y569）不连续，不再把 key 字形撑高。
        // glyph_top/glyph_bottom 保持旧口径（忽略线带几何行），拍号几何/模板继续用它。
        int best_top = -1;
        int best_bottom = -1;
        int best_len = 0;
        int bit_top = -1;
        for (int row = 0; row <= band.height; ++row) {
            bool any = false;
            if (row < band.height) {
                for (int column = run.x0; column <= run.x1; ++column) {
                    if (band.at(column, row) != 0) {
                        any = true;
                        break;
                    }
                }
            }
            if (any) {
                if (bit_top < 0) {
                    bit_top = row;
                }
            } else if (bit_top >= 0) {
                const int length = row - bit_top;
                if (length > best_len) {
                    best_len = length;
                    best_top = bit_top;
                    best_bottom = row - 1;
                }
                bit_top = -1;
            }
        }
        if (best_len > 0) {
            item.run.top = best_top;
            item.run.bottom = best_bottom;
        }
        // 谱号高度仍按旧口径的完整墨行范围（含谱线邻近的短墨段），不受 key 字形收窄影响。
        for (int row = 0; row < band.height; ++row) {
            bool any = false;
            for (int column = run.x0; column <= run.x1; ++column) {
                if (band.at_without_line_rows(column, row) != 0) {
                    any = true;
                    break;
                }
            }
            if (any) {
                if (item.raw_top < 0) {
                    item.raw_top = row;
                }
                item.raw_bottom = row;
            }
        }
        if (!refine) {
            // 低音/未细化行保持旧口径：字形范围 = 忽略线带几何行后的全部墨行（同旧 run），
            // 不做 halo 行过滤与 bits 最长段收窄。只有 treble 行启用新口径。
            item.run.top = item.raw_top;
            item.run.bottom = item.raw_bottom;
            item.glyph_top = item.raw_top;
            item.glyph_bottom = item.raw_bottom;
            item.split = item.raw_top < middle && item.raw_bottom > middle;
        }
        items.push_back(item);
    }
    std::sort(items.begin(), items.end(),
              [](const HeaderItem& a, const HeaderItem& b) { return a.abs_x0 < b.abs_x0; });
    return items;
}

int find_clef_index(const InkBand& band, const std::vector<HeaderItem>& items, double deg,
                    const SkeletonThresholds& thresholds, common::Rect& clef_component_box) {
    const double clef_min_height = thresholds.header.clef_min_height_deg;
    int clef_index = -1;
    for (std::size_t index = 0; index < items.size(); ++index) {
        const double width_deg = static_cast<double>(items[index].run.width()) / deg;
        const HeaderItem& candidate = items[index];
        const int raw_top = candidate.raw_top >= 0 ? candidate.raw_top : candidate.run.top;
        const int raw_bottom =
            candidate.raw_bottom >= 0 ? candidate.raw_bottom : candidate.run.bottom;
        const double height_deg = static_cast<double>(raw_bottom - raw_top + 1) / deg;
        if (width_deg >= thresholds.header.clef_min_width_deg &&
            width_deg <= thresholds.header.clef_max_width_deg && height_deg >= clef_min_height) {
            clef_index = static_cast<int>(index);
            break;
        }
        if (width_deg <= thresholds.header.clef_max_width_deg || height_deg < clef_min_height ||
            width_deg > 5.5) {
            continue;
        }
        const std::vector<GlyphComponent> components = glyph_components(band);
        int best_area = 0;
        for (const GlyphComponent& component : components) {
            if (component.x < items[index].run.x0 ||
                component.x + component.width - 1 > items[index].run.x1) {
                continue;
            }
            const double component_width = static_cast<double>(component.width) / deg;
            const double component_height = static_cast<double>(component.height) / deg;
            if (component_width < thresholds.header.clef_min_width_deg ||
                component_width > thresholds.header.clef_max_width_deg ||
                component_height < clef_min_height) {
                continue;
            }
            if (component.area > best_area) {
                best_area = component.area;
                clef_component_box =
                    common::Rect{band.origin_x + component.x, band.origin_y + component.y,
                                 component.width, component.height};
            }
        }
        if (!clef_component_box.empty()) {
            clef_index = static_cast<int>(index);
            break;
        }
    }
    return clef_index;
}

void resolve_band_clef(const Gray& gray, double cut, const std::vector<float>& lines,
                       double staff_top, double staff_bottom, double deg,
                       const SkeletonThresholds& thresholds, const InkBand& band,
                       const std::vector<HeaderItem>& items, int clef_index,
                       const common::Rect& clef_component_box, BandHeader& result) {
    if (clef_index < 0) {
        result.warnings.push_back(
            {"clef_not_found", "no clef-sized glyph at system header", std::nullopt});
    } else {
        const int clef_right = clef_component_box.empty()
                                   ? items[static_cast<std::size_t>(clef_index)].abs_x1
                                   : clef_component_box.x1();
        const int dot_x0 = clef_right + 1;
        const int dot_x1 = std::min(
            gray.width,
            clef_right + static_cast<int>(std::lround(thresholds.header.clef_dot_reach_deg * deg)));
        const InkBand dots_band =
            ink_band(gray, cut, dot_x0, static_cast<int>(std::lround(staff_top)), dot_x1,
                     static_cast<int>(std::lround(staff_bottom)) + 1, lines);
        int dots = 0;
        // 点对属于谱号字形：clef_box 要包住冒号，否则 header 切线会落在谱号和点之间，
        // 裁片把谱号切掉、冒号留在第一格（实测 gallery/yuai 每系统首格）。
        int dots_right = clef_right;
        for (const GlyphComponent& component : glyph_components(dots_band)) {
            const double width_deg = static_cast<double>(component.width) / deg;
            const double height_deg = static_cast<double>(component.height) / deg;
            bool dot = width_deg <= thresholds.header.clef_dot_max_deg &&
                       height_deg >= thresholds.header.clef_dot_min_height_deg &&
                       height_deg <= thresholds.header.clef_dot_max_deg;
            if (!dot ||
                component.area < static_cast<int>(std::lround(
                                     thresholds.header.clef_dot_min_area_deg2 * deg * deg))) {
                continue;
            }
            ++dots;
            // 搜索窗边界截断的组件不能用来撑 clef_box 右缘：窗右缘（clef 右侧 1.5deg）会探进
            // 紧跟的调号，升号露出的横杠能过“圆点”几何门，把 clef 框右缘撑到调号上（bass 3#
            // 的 clef 框因此盖住调号首列 → review 误判调号压在谱号上）。仍保留它的圆点计数
            // （有些 F 谱号的点对并进了 clef run，圆点数只由窗内残片提供；去掉计数会把 bass
            // 谱号判成 unknown）。
            if (component.x > 0 && component.x + component.width < dots_band.width) {
                dots_right =
                    std::max(dots_right, dots_band.origin_x + component.x + component.width - 1);
            }
        }
        const HeaderItem& clef_item = items[static_cast<std::size_t>(clef_index)];
        const int clef_top = clef_item.raw_top >= 0 ? clef_item.raw_top : clef_item.run.top;
        const int clef_bottom =
            clef_item.raw_bottom >= 0 ? clef_item.raw_bottom : clef_item.run.bottom;
        const common::Rect clef_base =
            clef_component_box.empty()
                ? common::Rect{clef_item.abs_x0, band.origin_y + clef_top, clef_item.run.width(),
                               clef_bottom - clef_top + 1}
                : clef_component_box;
        result.clef_box =
            common::Rect{clef_base.x, clef_base.y,
                         std::max(clef_base.x1(), dots_right) - clef_base.x, clef_base.height};
        if (dots >= 2) {
            result.clef = Clef::kBass;
            result.clef_explicit = true;
        } else {
            result.warnings.push_back(
                {"clef_dots_missing",
                 "clef-sized glyph found but F-clef dot pair missing; clef left Unknown",
                 common::Rect{clef_right, static_cast<int>(std::lround(staff_top)),
                              static_cast<int>(thresholds.header.clef_dot_reach_deg * deg),
                              static_cast<int>(staff_bottom - staff_top)}});
        }
    }
}

bool header_timesig_readable(const InkBand& band, const HeaderItem& item,
                             const std::vector<float>& lines, double deg,
                             const SkeletonThresholds& thresholds) {
    if (band.empty() || deg <= 0.0 || lines.size() < 2 || item.run.width() <= 0) {
        return false;
    }
    // 模板可读性不能绕过几何门：非 split 字形/调号簇只要上下半片过数字模板门就会被当拍号并
    // 终止 key 链。保留 split + 宽高带检查（与 is_timesig_geometry 同口径）。
    if (!is_timesig_geometry(item, deg, thresholds)) {
        return false;
    }
    const int middle = lines.size() >= 3
                           ? static_cast<int>(std::lround(lines[lines.size() / 2]))
                           : static_cast<int>(std::lround((lines.front() + lines.back()) / 2.0));
    const TimesigGlyph glyph = read_timesig_glyph(band, item, middle, deg, thresholds);
    return glyph.digits_ok && glyph.confidence >= thresholds.header.change_digit_accept;
}

int header_chain_end(const std::vector<HeaderItem>& items, const InkBand& band, int clef_index,
                     int clef_right, const std::vector<float>& lines, Clef clef, double deg,
                     const SkeletonThresholds& thresholds) {
    int chain_end = static_cast<int>(items.size());
    if (clef_index >= 0 && lines.size() >= 2) {
        const double staff_top = lines.front();
        const double staff_bottom = lines.back();
        int cursor = std::max(items[static_cast<std::size_t>(clef_index)].abs_x1, clef_right);
        for (std::size_t index = static_cast<std::size_t>(clef_index) + 1; index < items.size();
             ++index) {
            const HeaderItem& item = items[index];
            const double width_deg = static_cast<double>(item.run.width()) / deg;
            const double height_deg = static_cast<double>(item.run.bottom - item.run.top + 1) / deg;
            // 谱号圆点等小碎片（与 scan_band_key_chain 同口径跳过）不算 header 内容，
            // 否则会把调号链在第一个调号字形前截断（old_man sys7 单降号）。
            if (width_deg < thresholds.header.key_run_min_width_deg &&
                height_deg < thresholds.header.key_min_height_deg) {
                cursor = item.abs_x1;
                continue;
            }
            const double gap = static_cast<double>(item.abs_x0 - cursor);
            // 结构证据（与固定串内 gap 无关）：宽块若能按 ♯ 双竖笔成对 + 标准槽位分解，
            // 就是调号簇；拍号能读出上下半片数字（模板门）就是 time glyph。两者可跨过
            // join_gap（首调号紧邻 clef、或调号后留白 > join_gap 时仍须进入 header 链）。
            const bool wide_key_like = width_deg >= thresholds.header.key_cluster_min_width_deg &&
                                       height_deg >= thresholds.header.key_min_height_deg;
            const bool sharp_cluster =
                wide_key_like && clef != Clef::kUnknown &&
                decompose_sharp_cluster(band, lines, item, clef, deg, thresholds).has_value();
            const bool single_key_like = width_deg >= thresholds.header.key_run_min_width_deg &&
                                         width_deg <= thresholds.header.key_run_max_width_deg &&
                                         height_deg > thresholds.header.key_min_height_deg &&
                                         height_deg <= thresholds.header.key_max_height_deg;
            bool single_key_match = false;
            if (single_key_like && clef != Clef::kUnknown) {
                const KeyGlyphMatch match = classify_key_glyph(band, lines, item, deg, thresholds);
                single_key_match =
                    match.accepted || (match.kind == KeyGlyphKind::kSharp &&
                                       match.margin >= thresholds.header.key_match_min_margin);
            }
            const bool key_like = sharp_cluster || single_key_match;
            const bool time_like = is_timesig_geometry(item, deg, thresholds) ||
                                   header_timesig_readable(band, item, lines, deg, thresholds);
            if (gap > thresholds.header.join_gap_deg * deg && !time_like && !key_like) {
                chain_end = static_cast<int>(index);
                break;
            }
            const double page_top = band.origin_y + item.run.top;
            const double page_bottom = band.origin_y + item.run.bottom;
            if (page_top < staff_top - thresholds.header.item_staff_tol_deg * deg ||
                page_bottom > staff_bottom + thresholds.header.item_staff_tol_deg * deg) {
                // 调号/拍号会自然伸出谱表（高音 3♯ 簇顶可高出顶线 ~1.8deg）；只有非签名字形
                // 才在这里截断 header 链，避免把正文内容字形收入。调号字形几何（单字形或可
                // 分解的 ♯ 簇）与拍号模板可读性本身就是合法签名证据。
                const bool key_geometry = width_deg >= thresholds.header.key_run_min_width_deg &&
                                          width_deg <= thresholds.header.key_run_max_width_deg &&
                                          height_deg > thresholds.header.key_min_height_deg &&
                                          height_deg <= thresholds.header.key_max_height_deg;
                const bool signature_like =
                    key_geometry || key_like || time_like ||
                    !stroke_kinds(glyph_strokes(band, item.run, deg, thresholds), deg, thresholds)
                         .empty();
                if (!signature_like) {
                    chain_end = static_cast<int>(index);
                    break;
                }
            }
            if (width_deg >= thresholds.header.barline_like_width_deg &&
                height_deg >= thresholds.header.barline_like_height_deg &&
                width_deg < thresholds.header.key_cluster_min_width_deg) {
                chain_end = static_cast<int>(index);
                // CP5-B：|: 粗线宽 < key_cluster_min_width_deg（1.5deg）；更宽的 split 块可能是
                // 粘连调号簇（parade 2♯ 2.03 / go_go 2♯ 2.03 / hanabi 5♯ 5.06），不能终止链。
                break;
            }
            cursor = item.abs_x1;
        }
    }
    return chain_end;
}

void resolve_band_header_right(const Gray& gray, double deg, const SkeletonThresholds& thresholds,
                               const std::vector<HeaderItem>& items, int clef_index, int key_right,
                               int timesig_right, int fallback_right, BandHeader& result) {
    // 5) 该行 header 建议切线：谱号+调号、拍号各自右缘取 max，再加 end_pad。
    // 角色右缘已解析时只认这些已识别字形框：墨块并串 fallback 会把紧邻拍号的首音并入
    // header 串（gap<=join_gap），若再用它扩 header_right，切线就会越过首音切掉它。
    // fallback 仅在完全没有角色字形时兜底（随后 safe_header_cut 仍只落在空白列）。
    int clef_key_right = -1;
    if (clef_index >= 0) {
        // 用 clef_box 右缘（含 F 谱号冒号点对），否则 header 切线会落在谱号与点之间。
        clef_key_right = result.clef_box.empty()
                             ? items[static_cast<std::size_t>(clef_index)].abs_x1
                             : result.clef_box.x1();
    }
    clef_key_right = std::max(clef_key_right, key_right);
    result.clef_key_right = std::max(0, clef_key_right);
    result.header_string_right = std::max(0, fallback_right);
    int proposal = -1;
    const int role_right = std::max(clef_key_right, timesig_right);
    if (role_right >= 0) {
        proposal = role_right + static_cast<int>(std::lround(thresholds.header.end_pad_deg * deg));
    }
    if (proposal >= 0) {
        result.header_right = std::min(gray.width, proposal);
    } else if (fallback_right >= 0) {
        result.header_right = fallback_right;
        result.warnings.push_back(
            {"header_right_fallback",
             "no header glyph role resolved; header_right from glyph-string fallback",
             std::nullopt});
    } else {
        result.warnings.push_back(
            {"header_not_found", "no header glyph block found in search window", std::nullopt});
    }
}

} // namespace aiaomr::skeleton::detail
