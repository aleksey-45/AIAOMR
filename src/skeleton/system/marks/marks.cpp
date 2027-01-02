#include "marks.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

// S3 结构记号编排：detect_structure_marks 只做校验、文字带构建与各族调用；
// barline/repeat 族在 barlines.cpp，ending/navigation 族在本文件。
// 调用顺序 = 原单文件内的检测顺序（barline → xN → ending → 导航 warning），行为不变。

namespace aiaomr::skeleton::detail {

namespace {

// 首系统文字带里的 tempo 表达式（如 ♩ = 132 / Allegretto）：先试读数字 token；数字
// 字形可能被连笔/抗锯齿合并不成 token，则退回同带的多字词 token。两种都把文字 area 交给
// measure 排除出符头候选，避免 Allegretto 的最后字母 o 被读成符头。读不到数字时不猜 BPM。
void detect_tempo(const InkBand& band, const std::vector<std::vector<GlyphComponent>>& tokens,
                  const std::vector<common::Rect>& boxes, const SkeletonThresholds& thresholds,
                  int system_index, StructureMarks& marks) {
    if (system_index != 1 || tokens.empty()) {
        return;
    }
    for (const std::vector<GlyphComponent>& token : tokens) {
        if (token.size() < 2 || token.size() > 3) {
            continue;
        }
        int value = 0;
        bool numeric = true;
        for (const GlyphComponent& glyph : token) {
            const auto [digit, score] = match_text_digit(band, glyph, thresholds);
            (void)score;
            if (!digit.has_value()) {
                numeric = false;
                break;
            }
            value = value * 10 + digit.value();
        }
        if (!numeric || value < 40 || value > 400) {
            continue;
        }
        int min_x = band.width;
        int min_y = band.height;
        int max_x = 0;
        int max_y = 0;
        for (const GlyphComponent& glyph : token) {
            min_x = std::min(min_x, glyph.x);
            min_y = std::min(min_y, glyph.y);
            max_x = std::max(max_x, glyph.x + glyph.width);
            max_y = std::max(max_y, glyph.y + glyph.height);
        }
        const int box = box_containing(boxes, band.origin_x + (min_x + max_x) / 2);
        if (box < 0) {
            continue;
        }
        marks.tempo_text.push_back(
            TempoText{box, value,
                      common::Rect{band.origin_x + min_x - 1, band.origin_y + min_y - 1,
                                   max_x - min_x + 2, max_y - min_y + 2}});
    }
    for (const std::vector<GlyphComponent>& token : tokens) {
        if (token.size() < 4) {
            continue;
        }
        int min_x = band.width;
        int min_y = band.height;
        int max_x = 0;
        int max_y = 0;
        for (const GlyphComponent& glyph : token) {
            min_x = std::min(min_x, glyph.x);
            min_y = std::min(min_y, glyph.y);
            max_x = std::max(max_x, glyph.x + glyph.width);
            max_y = std::max(max_y, glyph.y + glyph.height);
        }
        const int box = box_containing(boxes, band.origin_x + (min_x + max_x) / 2);
        if (box < 0) {
            continue;
        }
        marks.tempo_text.push_back(
            TempoText{box, 0,
                      common::Rect{band.origin_x + min_x - 1, band.origin_y + min_y - 1,
                                   max_x - min_x + 2, max_y - min_y + 2}});
    }
}

// volta 括号的两端要向下折一小段（"⎴" 形）；只满足"细长横条"的符梁没有对称的端点钩。
bool bracket_end_hooks(const InkBand& band, const GlyphComponent& component, double deg,
                       const SkeletonThresholds& thresholds) {
    const double min_drop = thresholds.marks.ending_hook_min_drop_deg * deg;
    const int width = std::max(
        2, static_cast<int>(std::lround(thresholds.marks.ending_hook_max_width_deg * deg)));
    auto end_drop = [&](int start_column, int step) {
        int bottom = -1;
        for (int offset = 0; offset <= width; ++offset) {
            const int column = start_column + step * offset;
            if (column < 0 || column >= band.width) {
                break;
            }
            for (int row = 0; row < band.height; ++row) {
                if (band.at(column, row) != 0) {
                    bottom = std::max(bottom, row);
                }
            }
        }
        return bottom >= 0 && static_cast<double>(bottom - component.y) >= min_drop;
    };
    return end_drop(component.x, 1) && end_drop(component.x + component.width - 1, -1);
}

// S3 ending/volta 记号族：细长水平括号 + 两端向下短钩 + 括号左上 pass 数字三样证据齐全才记录；
// 符梁/多小节休止粗条只满足其中一两条，因此宁可不报也不产假阳性。
void detect_endings(const InkBand& text_band, const std::vector<GlyphComponent>& glyphs,
                    const std::vector<GlyphComponent>& band_components,
                    const std::vector<common::Rect>& boxes, double staff_top, double deg,
                    const SkeletonThresholds& thresholds, StructureMarks& marks) {
    // 3) ending/volta：必须同时有「细长水平括号 + 两端向下短钩 + 括号左上 pass 数字」三样
    //    证据才记 EndingHit。符梁/多小节休止粗条只满足其中一两条，因此宁可不报也不产假阳性；
    //    三样缺一就静默跳过（不产 warning），P 三曲上预期 0 条。括号形状沿用未筛选
    //    band_components（旧 glyph_components 口径），pass 数字用筛过的 glyphs；CC 只算一次。
    for (const GlyphComponent& component : band_components) {
        const double width_deg = static_cast<double>(component.width) / deg;
        const double height_deg = static_cast<double>(component.height) / deg;
        if (width_deg < thresholds.marks.ending_bracket_min_width_deg ||
            height_deg > thresholds.marks.ending_bracket_max_height_deg ||
            component.width <
                thresholds.marks.ending_bracket_min_thin_ratio * std::max(1, component.height)) {
            continue;
        }
        const double center_y =
            static_cast<double>(text_band.origin_y) + component.y + component.height / 2.0;
        if (staff_top - center_y < thresholds.marks.ending_bracket_min_lift_deg * deg) {
            continue; // 贴近谱线顶的细长横条是符梁，不是 volta 括号
        }
        const int left_x = text_band.origin_x + component.x;
        const int right_x = left_x + component.width - 1;
        const int from_box = box_containing(boxes, left_x);
        const int to_box = box_containing(boxes, right_x);
        if (from_box < 0 || to_box < 0 || to_box <= from_box) {
            continue;
        }
        if (!bracket_end_hooks(text_band, component, deg, thresholds)) {
            continue;
        }
        int pass = 0;
        const int pass_x0 = left_x;
        const int pass_x1 =
            left_x + static_cast<int>(std::lround(thresholds.marks.ending_pass_search_deg * deg));
        for (const GlyphComponent& glyph : glyphs) {
            const int glyph_x0 = text_band.origin_x + glyph.x;
            const int glyph_x1 = glyph_x0 + glyph.width;
            if (glyph_x1 <= pass_x0 || glyph_x0 >= pass_x1) {
                continue;
            }
            if (static_cast<double>(glyph.height) / deg < 0.5) {
                continue;
            }
            const auto [digit, score] = match_text_digit(text_band, glyph, thresholds);
            (void)score;
            if (digit.has_value()) {
                pass = digit.value();
                break;
            }
        }
        if (pass == 0) {
            continue; // 括号 + 钩有了但 pass 读不出：不猜、不产 ending
        }
        marks.endings.push_back({from_box, to_box, pass});
    }
}

// S3 导航记号族：Segno/Coda 形状模板与 Fine/D.C./D.S. 文字模板在本轮语料里没有样本，
// 为守住"零假阳性"，检测器只记录候选并给 warning；命中模板后才能升级为 NavigationHit。
void detect_navigation_candidates(const InkBand& text_band,
                                  const std::vector<std::vector<GlyphComponent>>& tokens,
                                  const std::vector<common::Rect>& boxes, double deg,
                                  const SkeletonThresholds& thresholds, StructureMarks& marks) {
    // 4) 导航记号（P1）：只报候选 warning，不硬猜。
    //    Segno/Coda 形状模板与 Fine/D.C./D.S. 文字模板在本轮语料（P 三曲）里没有样本，
    //    为守住"零假阳性"，检测器只记录候选并给 warning；命中模板后才能升级为 NavigationHit。
    for (const std::vector<GlyphComponent>& token : tokens) {
        if (token.size() < static_cast<std::size_t>(thresholds.marks.navigation_min_glyphs)) {
            continue;
        }
        const int token_x0 = text_band.origin_x + token.front().x;
        const int token_x1 = text_band.origin_x + token.back().x + token.back().width;
        if (static_cast<double>(token_x1 - token_x0) / deg <
            thresholds.marks.navigation_min_width_deg) {
            continue;
        }
        bool near_box_anchor = false;
        for (const common::Rect& box : boxes) {
            if (std::abs(token_x0 - box.x) <= thresholds.marks.printed_anchor_exclude_deg * deg) {
                near_box_anchor = true;
                break;
            }
        }
        if (near_box_anchor) {
            continue;
        }
        marks.warnings.push_back(
            {"navigation_candidate",
             "text token above staff is not a known navigation glyph; "
             "no template match, recorded as warning only",
             common::Rect{token_x0, text_band.origin_y, token_x1 - token_x0, text_band.height}});
    }
}

} // namespace

StructureMarks detect_structure_marks(const Gray& gray, const SystemCore& system,
                                      const std::vector<common::Rect>& boxes, double cut,
                                      const SkeletonThresholds& thresholds, int system_index) {
    StructureMarks marks;
    if (gray.empty() || system.staff_lines.size() < 2 || system.deg <= 0.0f || boxes.empty()) {
        marks.warnings.push_back(
            {"structure_invalid", "system has no staff lines/deg/boxes", std::nullopt});
        return marks;
    }
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const int scan_x0 = boxes.front().x;
    const int scan_x1 = boxes.back().x1();

    // 1) 全系统竖线 → 线簇；每个簇按与 box 右缘的位置关系归类为边界或内部记号。
    detect_barlines(gray, system, boxes, cut, thresholds, marks);

    // 2) 谱表上方文字带：xN 次数 / ending 括号与 pass / 导航候选
    //    文字带右端要盖过系统末条小节线：kletka 的 xN "4x" 印在末条小节线右侧约 1.5deg。
    const int text_y0 =
        static_cast<int>(std::lround(staff_top - thresholds.marks.text_band_up_deg * deg));
    const int text_y1 =
        static_cast<int>(std::lround(staff_top - thresholds.marks.text_band_gap_deg * deg));
    const int text_x1 = std::min(gray.width, scan_x1 + static_cast<int>(std::lround(3.0 * deg)));
    const InkBand text_band = ink_band(gray, cut, scan_x0, text_y0, text_x1, text_y1);
    // 文字带连通域只算一次：未筛选 components 供 ending 括号形状判断（旧口径），按字号筛过的
    // glyphs 供 xN / ending pass / 导航 token；两者共用同一份 CC 结果。
    const std::vector<GlyphComponent> band_components = glyph_components(text_band);
    const std::vector<GlyphComponent> glyphs = filter_text_glyphs(band_components, deg, thresholds);
    const std::vector<std::vector<GlyphComponent>> tokens = tokenize(glyphs, deg, thresholds);

    detect_repeats(text_band, tokens, boxes, deg, thresholds, marks);
    detect_endings(text_band, glyphs, band_components, boxes, staff_top, deg, thresholds, marks);
    detect_navigation_candidates(text_band, tokens, boxes, deg, thresholds, marks);
    if (system_index == 1) {
        // tempo 文字常高于普通重复/ending 文字带（本谱 Allegretto / ♩=132 在顶线上方约
        // 4.6–7deg）；首系统单独向上扩 8deg 找数字 token，不改变原有 3.4deg 结构带。
        const int tempo_y0 = std::max(0, static_cast<int>(std::lround(staff_top - 8.0 * deg)));
        const InkBand tempo_band = ink_band(gray, cut, scan_x0, tempo_y0, text_x1, text_y1);
        const std::vector<GlyphComponent> tempo_glyphs = text_glyphs(tempo_band, deg, thresholds);
        const std::vector<std::vector<GlyphComponent>> tempo_tokens =
            tokenize(tempo_glyphs, deg, thresholds);
        detect_tempo(tempo_band, tempo_tokens, boxes, thresholds, system_index, marks);
    }
    return marks;
}

} // namespace aiaomr::skeleton::detail
