// T21 调号字形分类：T01 sharp/flat/natural 原型 + T02 binary F1（1px 容差 + 谱线 mask）。
// 观测 = 已擦谱线的 header band 中该列 run（只提供字形中心）；模板按 deg 物理尺寸锁定长宽
// 并缓存，不再重采样到 run 紧框。对模板中落在谱线行上的墨迹清零（观测行已被擦掉；T02
// score_binary_at 无 mask 参数，清零等价于 mask，且不改变 coverage/precision 的分母口径）。
// 只评分、不算门；门在调用方按 key_match_accept/min_margin。

#include "meta_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
#include "aiaomr/common/glyph_match/glyph_match.hpp"

namespace aiaomr::skeleton::detail {
namespace {

bool better_score(double score, double coverage, double precision, double best_score,
                  double best_coverage, double best_precision) {
    if (score != best_score) {
        return score > best_score;
    }
    if (coverage != best_coverage) {
        return coverage > best_coverage;
    }
    return precision > best_precision;
}

struct ClusterStem {
    double center_x{0.0};
    double center_y{0.0};
    double width{0.0};
};

// 粘连调号簇内按竖向墨程提取竖笔；sharp 每枚两笔、flat 每枚一笔，共用同一提取口径。
std::vector<ClusterStem> cluster_stems(const InkBand& band, const HeaderItem& item, double deg,
                                       const SkeletonThresholds& thresholds) {
    std::vector<ClusterStem> stems;
    if (band.empty() || deg <= 0.0) {
        return stems;
    }
    const int x0 = item.run.x0;
    const int x1 = item.run.x1 + 1;
    const int y0 = item.run.top;
    const int y1 = item.run.bottom + 1;
    if (x0 < 0 || y0 < 0 || x1 > band.width || y1 > band.height || x1 <= x0 || y1 <= y0) {
        return stems;
    }
    const double min_span = thresholds.header.key_cluster_stem_min_span_deg * deg;
    std::vector<int> cols;
    std::vector<int> tops;
    std::vector<int> bottoms;
    for (int col = x0; col < x1; ++col) {
        int top = -1;
        int bottom = -1;
        for (int row = y0; row < y1; ++row) {
            if (band.at_without_line_rows(col, row) != 0) {
                if (top < 0) {
                    top = row;
                }
                bottom = row;
            }
        }
        if (top >= 0 && static_cast<double>(bottom - top + 1) >= min_span) {
            cols.push_back(col);
            tops.push_back(top);
            bottoms.push_back(bottom);
        }
    }
    std::size_t index = 0;
    while (index < cols.size()) {
        std::size_t end = index;
        int group_top = tops[index];
        int group_bottom = bottoms[index];
        while (end + 1 < cols.size() && cols[end + 1] == cols[end] + 1) {
            ++end;
            group_top = std::min(group_top, tops[end]);
            group_bottom = std::max(group_bottom, bottoms[end]);
        }
        const double width = static_cast<double>(end - index + 1) / deg;
        if (width >= thresholds.header.key_cluster_stem_min_width_deg &&
            width <= thresholds.marks.stroke_max_width_deg) {
            ClusterStem stem;
            stem.center_x = (static_cast<double>(cols[index]) + cols[end]) / 2.0;
            stem.center_y = (static_cast<double>(group_top) + group_bottom) / 2.0;
            stem.width = width;
            stems.push_back(stem);
        }
        index = end + 1;
    }
    // 实际擦线去掉浅灰线 halo 后，个别列会露出 2px（.12deg）碎片；真 sharp 竖笔同簇内
    // 粗细相近（hanabi .18 vs 碎片 .12）。按簇内中位笔宽相对过滤 <0.75× 中位的碎片，
    // 不提高绝对 min width（go_go/parade 的真 2px 笔在各自簇内仍是中位粗细）。
    if (stems.size() >= 4) {
        std::vector<double> widths;
        widths.reserve(stems.size());
        for (const ClusterStem& stem : stems) {
            widths.push_back(stem.width);
        }
        const std::size_t mid = widths.size() / 2;
        std::nth_element(widths.begin(), widths.begin() + static_cast<std::ptrdiff_t>(mid),
                         widths.end());
        const double median_width = widths[mid];
        stems.erase(std::remove_if(stems.begin(), stems.end(),
                                   [median_width](const ClusterStem& stem) {
                                       return stem.width < median_width * 0.75;
                                   }),
                    stems.end());
    }
    return stems;
}

} // namespace
KeyGlyphMatch classify_key_glyph(const InkBand& band, const std::vector<float>& /*lines*/,
                                 const HeaderItem& item, double deg,
                                 const SkeletonThresholds& thresholds) {
    KeyGlyphMatch result;
    if (band.empty() || deg <= 0.0 || item.run.width() <= 0) {
        return result;
    }
    const int x = item.run.x0;
    const int y = item.run.top;
    const int w = item.run.width();
    const int h = item.run.bottom - item.run.top + 1;
    if (x < 0 || y < 0 || x + w > band.width || y + h > band.height) {
        return result;
    }
    // 窄单竖笔（符干 0.21–0.35deg）在 4–5px 宽时重采样后的 ♯/♭ 模板近似实心竖条，F1 会虚高；
    // 真调号最窄原型（natural 0.668deg × 最小渲染比例 0.70 = 0.468deg）仍在门内。
    if (static_cast<double>(w) / deg < thresholds.header.key_match_min_width_deg) {
        return result;
    }
    const std::span<const common::glyph_match::BinaryTemplate> bank =
        common::glyph_match::clef_acc_binary_prototypes_for_deg(deg);
    if (bank.empty()) {
        return result;
    }
    // 模板按 deg 锁定原型物理尺寸；不再拉伸到 run bbox。run 只提供字形中心，模板在
    // 自身锁定尺寸上取同名 ROI；尺寸/位置不符直接由 F1 的 coverage/precision 拒绝。
    const double center_x = static_cast<double>(x) + w / 2.0;
    const double center_y = static_cast<double>(y) + h / 2.0;
    const std::size_t kind_count = common::glyph_match::kAccidentalCandidateKinds.size();
    std::array<double, common::glyph_match::kAccidentalCandidateKinds.size()> kind_score{};
    std::array<int, common::glyph_match::kAccidentalCandidateKinds.size()> kind_prototype{};
    kind_prototype.fill(-1);
    for (std::size_t slot = 0; slot < kind_count; ++slot) {
        const auto kind =
            common::glyph_match::kAccidentalCandidateKinds[static_cast<std::size_t>(slot)];
        const int begin = common::glyph_templates::clef_acc_kind_begin(kind);
        const int count = common::glyph_templates::clef_acc_kind_count(kind);
        double best_score = -1.0;
        double best_coverage = 0.0;
        double best_precision = 0.0;
        int best_index = -1;
        for (int offset = 0; offset < count; ++offset) {
            const int index = begin + offset;
            if (index < 0 || static_cast<std::size_t>(index) >= bank.size()) {
                continue;
            }
            common::glyph_match::BinaryTemplate tmpl = bank[static_cast<std::size_t>(index)];
            if (tmpl.empty()) {
                continue;
            }
            if (tmpl.width > band.width || tmpl.height > band.height) {
                continue;
            }
            const int tx = std::clamp(static_cast<int>(std::lround(center_x - tmpl.width / 2.0)), 0,
                                      band.width - tmpl.width);
            const int ty = std::clamp(static_cast<int>(std::lround(center_y - tmpl.height / 2.0)),
                                      0, band.height - tmpl.height);
            const std::size_t template_pixels =
                static_cast<std::size_t>(tmpl.width) * static_cast<std::size_t>(tmpl.height);
            std::vector<std::uint8_t> target(template_pixels, 0);
            std::vector<std::uint8_t> mask(template_pixels, 0);
            for (int row = 0; row < tmpl.height; ++row) {
                for (int col = 0; col < tmpl.width; ++col) {
                    const int bx = tx + col;
                    const int by = ty + row;
                    const std::size_t pixel =
                        static_cast<std::size_t>(row) * static_cast<std::size_t>(tmpl.width) +
                        static_cast<std::size_t>(col);
                    // 旧口径：谱线几何行视为空；纯线 mask 只清实际被擦的线墨，字形笔画保留。
                    target[pixel] = band.at_without_line_rows(bx, by) != 0 ? 1 : 0;
                    const std::size_t band_p =
                        static_cast<std::size_t>(by) * band.width + static_cast<std::size_t>(bx);
                    bool line_row = false;
                    const int abs_y = band.origin_y + by;
                    for (const LineInkSpan& span : band.line_spans) {
                        if (span.valid() && abs_y >= span.top && abs_y <= span.bottom) {
                            line_row = true;
                            break;
                        }
                    }
                    mask[pixel] = line_row || band.erased[band_p] != 0 ? 1 : 0;
                }
            }
            const common::glyph_match::BinaryImageView target_view =
                common::glyph_match::binary_view(target, tmpl.width, tmpl.height);
            for (std::size_t pixel = 0; pixel < template_pixels; ++pixel) {
                if (mask[pixel] != 0) {
                    tmpl.pixels[pixel] = 0;
                }
            }
            const common::glyph_match::TemplateScore score =
                common::glyph_match::score_binary_at(target_view, tmpl, 0, 0);
            if (best_index < 0 || better_score(score.score, score.coverage, score.precision,
                                               best_score, best_coverage, best_precision)) {
                best_score = score.score;
                best_coverage = score.coverage;
                best_precision = score.precision;
                best_index = index;
            }
        }
        if (best_index >= 0) {
            kind_score[slot] = best_score;
            kind_prototype[slot] = best_index;
        }
    }
    int top = -1;
    int second = -1;
    for (std::size_t slot = 0; slot < kind_count; ++slot) {
        if (kind_prototype[static_cast<std::size_t>(slot)] < 0) {
            continue;
        }
        if (top < 0 || kind_score[static_cast<std::size_t>(slot)] >
                           kind_score[static_cast<std::size_t>(top)]) {
            second = top;
            top = static_cast<int>(slot);
        } else if (second < 0 || kind_score[static_cast<std::size_t>(slot)] >
                                     kind_score[static_cast<std::size_t>(second)]) {
            second = slot;
        }
    }
    if (top < 0) {
        return result;
    }
    const auto top_kind =
        common::glyph_match::kAccidentalCandidateKinds[static_cast<std::size_t>(top)];
    switch (top_kind) {
    case common::glyph_templates::ClefAccKind::kSharp:
        result.kind = KeyGlyphKind::kSharp;
        break;
    case common::glyph_templates::ClefAccKind::kFlat:
        result.kind = KeyGlyphKind::kFlat;
        break;
    default:
        result.kind = KeyGlyphKind::kNatural;
        break;
    }
    result.prototype = kind_prototype[static_cast<std::size_t>(top)];
    result.score = kind_score[static_cast<std::size_t>(top)];
    result.second_score = second >= 0 ? kind_score[static_cast<std::size_t>(second)] : 0.0;
    result.margin = result.score - result.second_score;
    result.accepted = result.score >= thresholds.header.key_match_accept &&
                      result.margin >= thresholds.header.key_match_min_margin;
    return result;
}

KeySequenceResult resolve_key_sequence(std::span<const KeyGlyphKind> kinds,
                                       const SkeletonThresholds& thresholds) {
    KeySequenceResult out;
    if (kinds.empty()) {
        return out;
    }
    int fifths = 0;
    bool has_sharp = false;
    bool has_flat = false;
    for (const KeyGlyphKind kind : kinds) {
        if (kind == KeyGlyphKind::kNatural) {
            // 换调时 ♮ 先取消旧调号：抵消一个已有升降号；当前 0（开头的取消串/取消到 0）忽略。
            if (fifths > 0) {
                --fifths;
            } else if (fifths < 0) {
                ++fifths;
            }
            continue;
        }
        if (kind == KeyGlyphKind::kSharp) {
            if (has_flat) {
                out.uncertain = true;
                return out;
            }
            has_sharp = true;
            ++fifths;
        } else {
            if (has_sharp) {
                out.uncertain = true;
                return out;
            }
            has_flat = true;
            --fifths;
        }
        if (std::abs(fifths) > static_cast<int>(thresholds.header.key_max_accidentals)) {
            out.uncertain = true;
            return out;
        }
    }
    out.explicit_ok = true;
    out.fifths = fifths;
    return out;
}

// 标准调号 bbox 中心位置表（相对谱表顶线，deg）。bass ♯/treble ♯ 中心≈音位；♭ 字形 bbox
// 中心在音位上方约 0.52deg（CP5-C 实测 go_go 真 4♭：2.47/0.98/2.98/1.47 ↔ 音位
// 3.0/1.5/3.5/2.0）；♮ 中心≈音位。
double key_bbox_slot_deg(Clef clef, KeyGlyphKind kind, int ordinal) {
    if (ordinal < 0 || ordinal > 6) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    static const double kBassSharp[7] = {1.0, 2.5, 0.5, 2.0, 3.5, 1.5, 3.0};
    static const double kBassFlat[7] = {2.48, 0.98, 2.98, 1.48, 3.48, 1.98, 0.48};
    static const double kTrebleSharp[7] = {0.0, 1.5, -0.5, 1.0, 2.5, 0.5, 2.0};
    static const double kTrebleFlat[7] = {1.48, -0.02, 1.98, 0.48, 2.48, 0.98, 2.98};
    if (kind == KeyGlyphKind::kSharp) {
        return clef == Clef::kTreble ? kTrebleSharp[ordinal] : kBassSharp[ordinal];
    }
    return clef == Clef::kTreble ? kTrebleFlat[ordinal] : kBassFlat[ordinal];
}

double key_natural_slot_deg(Clef clef, bool cancel_flat, int ordinal) {
    if (ordinal < 0 || ordinal > 6) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    // ♮ 的字形中心≈被取消升降号的音位：♭ 音位 = ♭ bbox 槽 + 0.52；♯ 音位 = ♯ bbox 槽。
    static const double kBassFlatPos[7] = {3.0, 1.5, 3.5, 2.0, 4.0, 2.5, 1.0};
    static const double kBassSharpPos[7] = {1.0, 2.5, 0.5, 2.0, 3.5, 1.5, 3.0};
    static const double kTrebleFlatPos[7] = {2.0, 0.5, 2.5, 1.0, 3.0, 1.5, 3.5};
    static const double kTrebleSharpPos[7] = {0.0, 1.5, -0.5, 1.0, 2.5, 0.5, 2.0};
    if (cancel_flat) {
        return clef == Clef::kTreble ? kTrebleFlatPos[ordinal] : kBassFlatPos[ordinal];
    }
    return clef == Clef::kTreble ? kTrebleSharpPos[ordinal] : kBassSharpPos[ordinal];
}

bool key_glyph_position_ok(Clef clef, const std::vector<float>& lines, double deg,
                           int band_origin_y, KeyGlyphKind kind, int ordinal,
                           const HeaderItem& item, const SkeletonThresholds& thresholds) {
    if (deg <= 0.0 || lines.size() < 2 || kind == KeyGlyphKind::kNatural) {
        return false;
    }
    const double slot = key_bbox_slot_deg(clef, kind, ordinal);
    if (std::isnan(slot)) {
        return false;
    }
    const double cy = static_cast<double>(band_origin_y) +
                      static_cast<double>(item.run.top + item.run.bottom) / 2.0;
    const double rel = (cy - lines.front()) / deg;
    return std::abs(rel - slot) <= thresholds.header.key_slot_tolerance_deg;
}

bool accidental_has_tight_head(const Gray& gray, double cut, const std::vector<float>& lines,
                               const HeaderItem& item, double item_center_y, double deg,
                               const SkeletonThresholds& thresholds) {
    if (gray.empty() || deg <= 0.0 || item.run.width() <= 0 || lines.size() < 2) {
        return false;
    }
    // 页面上另取右向 ROI：header band 右缘可能截在临时号之后（go_go m149 band x1≈436，
    // 符头 x450..485 不在 band 内 → 只看 band 会把临时号当调号）。
    const int rx0 = std::min(gray.width - 1, item.abs_x1 + 1);
    const int rx1 = std::min(
        gray.width, item.abs_x1 +
                        static_cast<int>(std::lround((thresholds.header.key_head_gap_max_deg +
                                                      thresholds.header.key_head_max_width_deg) *
                                                     deg)) +
                        1);
    const int ry0 = std::max(
        0, static_cast<int>(std::lround(lines.front() - thresholds.header.band_pad_deg * deg)));
    const int ry1 = std::min(
        gray.height,
        static_cast<int>(std::lround(lines.back() + thresholds.header.band_pad_deg * deg)) + 1);
    if (rx1 - rx0 < 3 || ry1 - ry0 < 3) {
        return false;
    }
    const InkBand roi = ink_band(gray, cut, rx0, ry0, rx1, ry1, lines);
    if (roi.empty()) {
        return false;
    }
    const int rw = roi.width;
    const int rh = roi.height;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(rw) * static_cast<std::size_t>(rh),
                                     0);
    for (int row = 0; row < rh; ++row) {
        for (int col = 0; col < rw; ++col) {
            // tight-head 形状门沿用旧“线带行清空”几何视图：纯线擦除后符头与符干保留连通，
            // 不按行切会合成大块而 head_like 失配；这里只切几何，不改 band 字形模板。
            pixels[static_cast<std::size_t>(row) * static_cast<std::size_t>(rw) +
                   static_cast<std::size_t>(col)] = roi.at_without_line_rows(col, row) != 0 ? 1 : 0;
        }
    }
    std::vector<std::uint8_t> visited(pixels.size(), 0);
    std::vector<int> stack;
    struct Comp {
        int min_x{0};
        int max_x{0};
        int min_y{0};
        int max_y{0};
        int area{0};
    };
    std::vector<Comp> comps;
    for (int row = 0; row < rh; ++row) {
        for (int col = 0; col < rw; ++col) {
            const std::size_t start = static_cast<std::size_t>(row) * static_cast<std::size_t>(rw) +
                                      static_cast<std::size_t>(col);
            if (pixels[start] == 0 || visited[start] != 0) {
                continue;
            }
            Comp comp;
            comp.min_x = col;
            comp.max_x = col;
            comp.min_y = row;
            comp.max_y = row;
            stack.clear();
            stack.push_back(static_cast<int>(start));
            visited[start] = 1;
            while (!stack.empty()) {
                const int current = stack.back();
                stack.pop_back();
                const int cy = current / rw;
                const int cx = current % rw;
                ++comp.area;
                comp.min_x = std::min(comp.min_x, cx);
                comp.max_x = std::max(comp.max_x, cx);
                comp.min_y = std::min(comp.min_y, cy);
                comp.max_y = std::max(comp.max_y, cy);
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int ny = cy + dy;
                        const int nx = cx + dx;
                        if (ny < 0 || ny >= rh || nx < 0 || nx >= rw) {
                            continue;
                        }
                        const std::size_t next =
                            static_cast<std::size_t>(ny) * static_cast<std::size_t>(rw) +
                            static_cast<std::size_t>(nx);
                        if (pixels[next] != 0 && visited[next] == 0) {
                            visited[next] = 1;
                            stack.push_back(static_cast<int>(next));
                        }
                    }
                }
            }
            comps.push_back(comp);
        }
    }
    // 谱线擦除把落在谱线上的实心/空心符头切成上下两半（h~0.37 各半）；同一 head 的上下
    // 半在 x 上高度重叠、纵向只隔被擦掉的实际谱线行。先逐个组件判 head-like
    // （tenkyuu/seiza 的 hollow 符头落在间上，本身完整；若先合并会把下方符干/符尾残段并进来把
    // h 撑过 1.10 而漏判），单组件都不中再合并上下半（go_go 4♭+首音♭ 符头在 B2 线上）。
    const auto head_like = [&](int min_x, int max_x, int min_y, int max_y, int area,
                               bool allow_wide) {
        const double gap = (static_cast<double>(roi.origin_x + min_x) - item.abs_x1) / deg;
        const double width = static_cast<double>(max_x - min_x + 1) / deg;
        const double height = static_cast<double>(max_y - min_y + 1) / deg;
        const double comp_cy =
            static_cast<double>(roi.origin_y) + static_cast<double>(min_y + max_y) / 2.0;
        const double dy = (comp_cy - item_center_y) / deg;
        const double fill = static_cast<double>(area) / (static_cast<double>(max_x - min_x + 1) *
                                                         static_cast<double>(max_y - min_y + 1));
        const double max_width = allow_wide ? thresholds.header.key_head_wide_max_width_deg
                                            : thresholds.header.key_head_max_width_deg;
        return gap >= 0.0 && gap <= thresholds.header.key_head_gap_max_deg &&
               width >= thresholds.header.key_head_min_width_deg && width <= max_width &&
               height >= thresholds.header.key_head_min_height_deg &&
               height <= thresholds.header.key_head_max_height_deg &&
               dy >= thresholds.header.key_head_min_dy_deg &&
               dy <= thresholds.header.key_head_max_dy_deg &&
               fill >= thresholds.header.key_head_min_fill_ratio;
    };
    for (const Comp& comp : comps) {
        if (head_like(comp.min_x, comp.max_x, comp.min_y, comp.max_y, comp.area, false) ||
            head_like(comp.min_x, comp.max_x, comp.min_y, comp.max_y, comp.area, true)) {
            return true;
        }
    }
    // 线带几何行（roi.line_spans）在 tight-head 形状视图里被清空；merge gap 取 ROI 内
    // 实际线带连续行数（实测上下沿），不再用固定 pad 或整行擦除行表。
    std::vector<uint8_t> line_row(static_cast<std::size_t>(rh), 0);
    for (const LineInkSpan& span : roi.line_spans) {
        if (!span.valid()) {
            continue;
        }
        for (int abs_y = span.top; abs_y <= span.bottom; ++abs_y) {
            const int row = abs_y - roi.origin_y;
            if (row >= 0 && row < rh) {
                line_row[static_cast<std::size_t>(row)] = 1;
            }
        }
    }
    int merge_gap = -1;
    int run = 0;
    for (int row = 0; row < rh; ++row) {
        if (line_row[static_cast<std::size_t>(row)] != 0) {
            ++run;
            merge_gap = std::max(merge_gap, run);
        } else {
            run = 0;
        }
    }
    std::vector<std::uint8_t> merged(comps.size(), 0);
    for (std::size_t i = 0; i < comps.size(); ++i) {
        if (merged[i] != 0) {
            continue;
        }
        Comp head = comps[i];
        merged[i] = 1;
        bool changed = true;
        while (changed) {
            changed = false;
            for (std::size_t j = 0; j < comps.size(); ++j) {
                if (merged[j] != 0) {
                    continue;
                }
                const Comp& other = comps[j];
                const int overlap =
                    std::min(head.max_x, other.max_x) - std::max(head.min_x, other.min_x) + 1;
                const int head_width = head.max_x - head.min_x + 1;
                const int other_width = other.max_x - other.min_x + 1;
                const int vertical_gap =
                    std::max(head.min_y, other.min_y) - std::min(head.max_y, other.max_y) - 1;
                // 只合并宽度相近的上下半（≥60% of both widths）；细符干/符尾（4px）不与
                // 符头（20px+）合并。
                if (overlap * 10 >= head_width * 6 && overlap * 10 >= other_width * 6 &&
                    vertical_gap >= 0 && vertical_gap <= merge_gap) {
                    head.min_x = std::min(head.min_x, other.min_x);
                    head.max_x = std::max(head.max_x, other.max_x);
                    head.min_y = std::min(head.min_y, other.min_y);
                    head.max_y = std::max(head.max_y, other.max_y);
                    head.area += other.area;
                    merged[j] = 1;
                    changed = true;
                }
            }
        }
        if (head_like(head.min_x, head.max_x, head.min_y, head.max_y, head.area, false) ||
            head_like(head.min_x, head.max_x, head.min_y, head.max_y, head.area, true)) {
            return true;
        }
    }
    return false;
}

std::optional<KeyClusterMatch>
decompose_sharp_cluster(const InkBand& band, const std::vector<float>& lines,
                        const HeaderItem& item, Clef clef, double deg,
                        const SkeletonThresholds& thresholds, int first_ordinal) {
    KeyClusterMatch result;
    if (band.empty() || deg <= 0.0 || lines.size() < 2 || clef == Clef::kUnknown) {
        return std::nullopt;
    }
    const std::vector<ClusterStem> stems = cluster_stems(band, item, deg, thresholds);
    const int pairs = static_cast<int>(stems.size()) / 2;
    if (stems.size() < 4 || stems.size() % 2 != 0 || first_ordinal < 0 ||
        first_ordinal + pairs > 7) {
        return std::nullopt;
    }
    for (int pair = 0; pair < pairs; ++pair) {
        const ClusterStem& left = stems[static_cast<std::size_t>(2 * pair)];
        const ClusterStem& right = stems[static_cast<std::size_t>(2 * pair + 1)];
        const double dx = (right.center_x - left.center_x) / deg;
        if (dx < 0.25 || dx > 0.80) {
            return std::nullopt;
        }
        const double mid_y =
            static_cast<double>(band.origin_y) + (left.center_y + right.center_y) / 2.0;
        const double rel = (mid_y - lines.front()) / deg;
        // 单个 3♯/5♯ 列段可能被 1px 空列拆成单字形 + 续接宽块（C♯+G♯）；first_ordinal
        // 为已确认的 ♯ 数，续接块按后续序位槽位校验，而不是总从 F♯ 槽位开始。
        const double slot = key_bbox_slot_deg(clef, KeyGlyphKind::kSharp, first_ordinal + pair);
        if (std::isnan(slot) || std::abs(rel - slot) > thresholds.header.key_slot_tolerance_deg) {
            return std::nullopt;
        }
    }
    result.count = pairs;
    result.box = common::Rect{item.abs_x0, band.origin_y + item.run.top, item.run.width(),
                              item.run.bottom - item.run.top + 1};
    return result;
}

std::optional<KeyClusterMatch> decompose_flat_cluster(const InkBand& band,
                                                      const std::vector<float>& lines,
                                                      const HeaderItem& item, Clef clef, double deg,
                                                      const SkeletonThresholds& thresholds,
                                                      int first_ordinal) {
    KeyClusterMatch result;
    if (band.empty() || deg <= 0.0 || lines.size() < 2 || clef == Clef::kUnknown) {
        return std::nullopt;
    }
    const std::vector<ClusterStem> stems = cluster_stems(band, item, deg, thresholds);
    if (stems.empty() || stems.size() > 7 || first_ordinal < 0 ||
        first_ordinal + static_cast<int>(stems.size()) > 7) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < stems.size(); ++index) {
        const double mid_y = static_cast<double>(band.origin_y) + stems[index].center_y;
        const double rel = (mid_y - lines.front()) / deg;
        const double slot =
            key_bbox_slot_deg(clef, KeyGlyphKind::kFlat, first_ordinal + static_cast<int>(index));
        if (std::isnan(slot) || std::abs(rel - slot) > thresholds.header.key_slot_tolerance_deg) {
            return std::nullopt;
        }
    }
    result.count = static_cast<int>(stems.size());
    result.box = common::Rect{item.abs_x0, band.origin_y + item.run.top, item.run.width(),
                              item.run.bottom - item.run.top + 1};
    return result;
}

} // namespace aiaomr::skeleton::detail