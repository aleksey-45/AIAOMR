// T21 调号字形分类：T01 sharp/flat/natural 原型 + T02 binary F1（1px 容差 + 谱线 mask）。
// 观测 = 已擦谱线的 header band 中该列 run 的紧框；模板重采样到同一紧框，并把落在谱线行上的
// 模板墨迹清零（观测行已被擦掉；T02 score_binary_at 无 mask 参数，清零等价于 mask，且不改变
// coverage/precision 的分母口径）。只评分、不算门；门在调用方按 key_match_accept/min_margin。

#include "meta_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

} // namespace

KeyGlyphMatch classify_key_glyph(const InkBand& band, const std::vector<float>& lines,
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
    std::vector<std::uint8_t> target(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            target[static_cast<std::size_t>(row) * static_cast<std::size_t>(w) +
                   static_cast<std::size_t>(col)] = band.at(x + col, y + row) != 0 ? 1 : 0;
        }
    }
    const common::glyph_match::BinaryImageView target_view =
        common::glyph_match::binary_view(target, w, h);
    const int page_top = band.origin_y + y;
    std::vector<bool> mask(static_cast<std::size_t>(h), false);
    for (const float line_y : lines) {
        const int center = static_cast<int>(std::lround(line_y)) - page_top;
        for (int delta = -common::kLineRowPadPx; delta <= common::kLineRowPadPx; ++delta) {
            const int row = center + delta;
            if (row >= 0 && row < h) {
                mask[static_cast<std::size_t>(row)] = true;
            }
        }
    }
    const std::span<const common::glyph_match::BinaryTemplate> bank =
        common::glyph_match::clef_acc_binary_prototypes();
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
            common::glyph_match::BinaryTemplate tmpl =
                common::glyph_match::resample_binary_template(bank[static_cast<std::size_t>(index)],
                                                              w, h);
            if (tmpl.empty()) {
                continue;
            }
            for (int row = 0; row < h; ++row) {
                if (!mask[static_cast<std::size_t>(row)]) {
                    continue;
                }
                std::fill(tmpl.pixels.begin() + static_cast<std::ptrdiff_t>(row) * w,
                          tmpl.pixels.begin() + static_cast<std::ptrdiff_t>(row + 1) * w, 0);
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

} // namespace aiaomr::skeleton::detail
