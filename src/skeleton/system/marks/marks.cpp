#include "marks.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

// S3 结构记号编排：detect_structure_marks 只做校验、文字带构建与三族调用，
// 判定细节在 marks_barlines.cpp / marks_ending.cpp / marks_navigation.cpp。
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
