#include "marks.hpp"

#include "../../internal/barline_evidence.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

// S3 结构记号编排：detect_structure_marks 只做校验、文字带构建与各族调用；
// barline/repeat/ending/navigation 族均在本文件（detect_barlines 另供单测直接调用）。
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

// S3 barline + repeat 记号族：全系统竖线 → 线簇 → 每格左/右缘的小节线/反复记号，
// 以及谱表上方文字带的 xN 次数。products 只写 StructureMarks 对应字段，判定/顺序与拆分前一致。

// 小节线/反复/xN/ending/导航判据来自旧 v0 tab/bars.py 与 skeleton_const.py，按新 deg 尺度
// 沿用；可调阈值由 SkeletonThresholds.marks 提供（默认 = 旧常量）。

BarlineKind classify_barline(const Cluster& cluster, double deg, int dots_left, int dots_right,
                             const SkeletonThresholds& thresholds) {
    if (dots_left >= 2 && dots_right >= 2) {
        return BarlineKind::kRepeatBoth;
    }
    if (dots_right >= 2) {
        return BarlineKind::kRepeatStart;
    }
    if (dots_left >= 2) {
        return BarlineKind::kRepeatEnd;
    }
    if (cluster.runs.size() >= 2) {
        bool thick = false;
        for (const Run& run : cluster.runs) {
            if (static_cast<double>(run.width()) / deg >= thresholds.marks.thick_line_deg) {
                thick = true;
                break;
            }
        }
        return thick ? BarlineKind::kFinal : BarlineKind::kDouble;
    }
    return BarlineKind::kSingle;
}

// 反复记号的 barline 结构证据：正向/反向反复线是双线（细+粗或两根细线），即使低分辨率下
// 两笔并成一条也会明显粗于单线（>= thick_line_deg）。单条细竖线（如和弦符干）不算。
bool has_repeat_barline_structure(const Cluster& cluster, double deg,
                                  const SkeletonThresholds& thresholds) {
    if (cluster.runs.size() >= 2) {
        return true;
    }
    const int width = cluster.last() - cluster.first() + 1;
    return static_cast<double>(width) / deg >= thresholds.marks.thick_line_deg;
}

// 读 xN 记号：token 形如 digits + x（kletka "4x"）或 x + digits。
bool read_times_token(const InkBand& band, const std::vector<GlyphComponent>& token, int* times,
                      const SkeletonThresholds& thresholds) {
    if (token.size() < 2) {
        return false;
    }
    struct DigitRead {
        bool ok{false};
        int value{0};
    };
    auto read_digit = [&](const GlyphComponent& glyph) {
        const auto [digit, score] = match_text_digit(band, glyph, thresholds);
        DigitRead read;
        read.ok = digit.has_value();
        read.value = digit.value_or(0);
        (void)score;
        return read;
    };
    // digits + x（末字形不是数字）
    {
        bool all_digits = true;
        int value = 0;
        for (std::size_t index = 0; index + 1 < token.size(); ++index) {
            const DigitRead read = read_digit(token[index]);
            if (!read.ok) {
                all_digits = false;
                break;
            }
            value = value * 10 + read.value;
        }
        const DigitRead last = read_digit(token.back());
        if (all_digits && !last.ok && value > 0) {
            *times = value;
            return true;
        }
    }
    // x + digits（首字形不是数字）
    {
        bool all_digits = true;
        int value = 0;
        for (std::size_t index = 1; index < token.size(); ++index) {
            const DigitRead read = read_digit(token[index]);
            if (!read.ok) {
                all_digits = false;
                break;
            }
            value = value * 10 + read.value;
        }
        const DigitRead first = read_digit(token.front());
        if (all_digits && !first.ok && value > 0) {
            *times = value;
            return true;
        }
    }
    return false;
}

void detect_repeats(const InkBand& text_band,
                    const std::vector<std::vector<GlyphComponent>>& tokens,
                    const std::vector<common::Rect>& boxes, double deg,
                    const SkeletonThresholds& thresholds, StructureMarks& marks) {
    const int last_box = static_cast<int>(boxes.size()) - 1;
    const int x_times_x0 = static_cast<int>(std::lround(static_cast<double>(boxes.back().x1()) -
                                                        thresholds.marks.x_times_back_deg * deg));
    const int x_times_x1 = static_cast<int>(std::lround(
        static_cast<double>(boxes.back().x1()) + thresholds.marks.x_times_forward_deg * deg));

    // 先找反复终止格，xN 次数记在它上面（无终止格则记在系统末格）。
    int repeat_end_box = -1;
    for (const BarlineHit& hit : marks.barlines) {
        if (hit.kind == BarlineKind::kRepeatEnd || hit.kind == BarlineKind::kRepeatBoth) {
            repeat_end_box = hit.box;
        }
    }
    for (const std::vector<GlyphComponent>& token : tokens) {
        const int token_x0 = text_band.origin_x + token.front().x;
        const int token_x1 = text_band.origin_x + token.back().x + token.back().width;
        const int token_center = (token_x0 + token_x1) / 2;
        if (token_center < x_times_x0 || token_center > x_times_x1) {
            continue;
        }
        int times = 0;
        if (!read_times_token(text_band, token, &times, thresholds)) {
            // 读不出次数不产 warning：候选区（系统右端）可能只是印刷号/装饰，
            // P 语料上逐系统报会淹没真正的问题（Lead 2026-11-17 反馈）。
            continue;
        }
        const int times_box = repeat_end_box >= 0 ? repeat_end_box : last_box;
        marks.repeats.push_back({times_box, times});
        break;
    }
}

} // namespace

void detect_barlines(const Gray& gray, const SystemCore& system,
                     const std::vector<common::Rect>& boxes, double cut,
                     const SkeletonThresholds& thresholds, StructureMarks& marks) {
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const double staff_bottom = system.staff_lines.back();
    const int scan_x0 = boxes.front().x;
    const int scan_x1 = boxes.back().x1();
    const int band_y0 = static_cast<int>(std::lround(staff_top));
    const int band_y1 = static_cast<int>(std::lround(staff_bottom)) + 1;
    // marks 原 bar_strokes 的行带下限：高度 <4px 不扫竖线（split 无此门，仍走共享扫描 height>0）。
    if (std::min(gray.height, band_y1) - std::max(0, band_y0) < 4) {
        return;
    }

    // 1) 全系统竖线 → 线簇；按与 box 右缘的位置关系归类。与 split 共用
    // internal/barline_evidence 的扫描/聚簇，并显式保留 marks 口径：只扫五线带、覆盖 >=0.85、
    // 列间隙 bar_column_merge_deg、簇间距 repeat_gap_deg、不做深墨/细线过滤。
    const int column_gap =
        std::max(1, static_cast<int>(std::lround(thresholds.marks.bar_column_merge_deg * deg)));
    const BarScanSpec scan_spec{.x0 = scan_x0,
                                .x1 = scan_x1 + static_cast<int>(std::lround(deg)),
                                .y0 = band_y0,
                                .y1 = band_y1,
                                .cut = cut,
                                .coverage = thresholds.marks.bar_coverage,
                                .coverage_inclusive = true,
                                .core_ratio = 0.0,
                                .column_gap = column_gap};
    std::vector<Cluster> clusters =
        cluster_bar_runs(scan_bar_runs(gray, scan_spec), thresholds.marks.repeat_gap_deg * deg);
    std::vector<int> boundary_hit(boxes.size(), -1);
    std::vector<BarlineKind> boundary_kind(boxes.size(), BarlineKind::kSingle);
    std::vector<int> left_hit(boxes.size(), 0);
    std::vector<BarlineKind> left_kind(boxes.size(), BarlineKind::kSingle);
    for (const Cluster& cluster : clusters) {
        const double center = cluster.center_x();
        int boundary = -1;
        for (std::size_t index = 0; index < boxes.size(); ++index) {
            if (std::abs(center - static_cast<double>(boxes[index].x1())) <=
                thresholds.marks.boundary_tol_deg * deg) {
                boundary = static_cast<int>(index);
                break;
            }
        }
        // marks 的圆点窗：左右各内缩 1 列、外端 lround；行按未圆整 staff_top 的页面绝对坐标。
        const int dots_left =
            count_repeat_dots(gray, cut, staff_top, staff_bottom, RepeatDotRowFrame::kPageStaffTop,
                              static_cast<int>(std::lround(
                                  cluster.first() - thresholds.common.repeat_dot_reach_deg * deg)),
                              cluster.first() - 1, deg, thresholds);
        const int dots_right =
            count_repeat_dots(gray, cut, staff_top, staff_bottom, RepeatDotRowFrame::kPageStaffTop,
                              cluster.last() + 1,
                              static_cast<int>(std::lround(
                                  cluster.last() + thresholds.common.repeat_dot_reach_deg * deg)),
                              deg, thresholds);
        const BarlineKind kind = classify_barline(cluster, deg, dots_left, dots_right, thresholds);
        if (boundary >= 0) {
            if (kind == BarlineKind::kRepeatStart &&
                boundary + 1 < static_cast<int>(boxes.size())) {
                // 分格边界上的 |: 是**右侧格**的左缘（反复段首格）。记在左缘槽，
                // 不能与右格右边界共用槽位，否则会被同一格的普通小节线覆盖。
                left_hit[static_cast<std::size_t>(boundary) + 1] = 1;
                left_kind[static_cast<std::size_t>(boundary) + 1] = kind;
            } else if (kind == BarlineKind::kRepeatStart) {
                // 系统末边界上的 |: 属于下一系统首格；本系统没有该格，只 warning 不硬塞。
                marks.warnings.push_back(
                    {"repeat_start_at_system_end",
                     "repeat start barline at system end; owning measure is on the next system",
                     common::Rect{cluster.first(), band_y0, cluster.last() - cluster.first() + 1,
                                  band_y1 - band_y0}});
            } else {
                boundary_hit[static_cast<std::size_t>(boundary)] = 1;
                boundary_kind[static_cast<std::size_t>(boundary)] = kind;
            }
            continue;
        }
        // 不在任何 box 右缘：只有**系统首格**（box 0）可能容纳被 measure_split 当系统装饰的
        // 起始反复记号（系统首 |:）——记在首格左缘；且必须有 barline 结构证据（repeat 双线/
        // 粗线 + 右侧圆点）。内部格里的单条竖线+圆点（和弦符干+附点）不是左缘 repeat_start；
        // 内部格的反复记号应落在分格边界（上面的 boundary 分支），其余忽略。
        if (kind == BarlineKind::kRepeatStart || kind == BarlineKind::kRepeatBoth) {
            const int box = box_containing(boxes, static_cast<int>(std::lround(center)));
            if (box == 0 && has_repeat_barline_structure(cluster, deg, thresholds)) {
                marks.barlines.push_back({box, kind, true});
            }
        }
    }
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        if (left_hit[index] > 0) {
            marks.barlines.push_back({static_cast<int>(index), left_kind[index], true});
        }
        if (boundary_hit[index] > 0) {
            marks.barlines.push_back({static_cast<int>(index), boundary_kind[index], false});
        }
    }
    // 同一格的左缘记号排在右缘前（确定顺序；api 层再按 measure/side/kind 全局稳定排序）。
    std::sort(marks.barlines.begin(), marks.barlines.end(),
              [](const BarlineHit& a, const BarlineHit& b) {
                  if (a.box != b.box) {
                      return a.box < b.box;
                  }
                  if (a.left_edge != b.left_edge) {
                      return a.left_edge;
                  }
                  return static_cast<int>(a.kind) < static_cast<int>(b.kind);
              });
}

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
