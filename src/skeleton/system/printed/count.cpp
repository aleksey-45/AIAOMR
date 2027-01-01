#include "internal.hpp"

#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

// 多小节休止计数入口：仅在粗条证据成立后读计数大字（见 count_bar.cpp）。

namespace aiaomr::skeleton::detail::printed {

CountReading read_count_digit(const Gray& gray, double cut, const SystemCore& system,
                              const common::Rect& box,
                              const SkeletonThresholds& thresholds) {
    CountReading reading;
    const SkeletonThresholds::Count& c = thresholds.count;
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const int y0 = static_cast<int>(std::lround(staff_top - c.band_up_deg * deg));
    const int y1 = static_cast<int>(std::lround(staff_top - c.band_bottom_deg * deg));
    const double segment_cut = cut;
    std::vector<Glyph> glyphs =
        component_glyphs(gray, segment_cut, y0, y1, box.x, box.x1(), system.staff_lines);
    if (glyphs.empty()) {
        return reading;
    }
    const int band_bottom = std::clamp(y1, 0, gray.height);
    struct CountGlyph {
        const Glyph* glyph{nullptr};
        common::glyph_match::GlyphMatch match;
    };
    std::vector<CountGlyph> marked;
    for (const Glyph& glyph : glyphs) {
        const double height_deg = glyph.rect.height / deg;
        const double aspect = static_cast<double>(glyph.rect.width) / glyph.rect.height;
        if (height_deg < c.digit_min_height_deg || height_deg > c.digit_max_height_deg) {
            continue;
        }
        if (aspect < c.digit_min_aspect || aspect > c.digit_max_aspect) {
            continue;
        }
        // 底边贴搜索带下边=字形连着谱线（高音/符干/加线），不是孤立计数大字。
        if (glyph.rect.y + glyph.rect.height >=
            band_bottom -
                std::max(1, static_cast<int>(std::lround(c.bottom_clear_deg * deg)))) {
            continue;
        }
        CountGlyph item;
        item.glyph = &glyph;
        const common::glyph_match::BinaryImageView mask_view{glyph.mask.ptr<std::uint8_t>(),
                                                             glyph.mask.cols, glyph.mask.rows,
                                                             static_cast<int>(glyph.mask.step)};
        const common::glyph_match::GrayImageView gray_view{glyph.gray.ptr<std::uint8_t>(),
                                                           glyph.gray.cols, glyph.gray.rows,
                                                           static_cast<int>(glyph.gray.step)};
        item.match = common::glyph_match::classify_count_glyph(mask_view, gray_view, c.digit_accept,
                                                               c.hole_centroid_tol);
        if (item.match.digit >= 0) {
            reading.shape_seen = true;
            reading.candidate_rects.push_back(glyph.rect);
        }
        marked.push_back(item);
    }
    // 两位计数（如 16/12）按底边/字高一致合并；P 页计数都是单字，不受影响。
    const double merge_gap_deg = thresholds.common.merge_gap_deg;
    const double merge_dy_deg = thresholds.common.merge_dy_deg;
    const double merge_dh_ratio = thresholds.common.merge_dh_ratio;
    std::vector<std::vector<const CountGlyph*>> tokens;
    for (const CountGlyph& item : marked) {
        if (!tokens.empty()) {
            const CountGlyph* last = tokens.back().back();
            const CountGlyph* first = tokens.back().front();
            const bool near = static_cast<double>(item.glyph->rect.x - last->glyph->rect.x1()) <=
                              merge_gap_deg * deg;
            const bool same_bottom =
                std::abs((item.glyph->rect.y + item.glyph->rect.height) -
                         (first->glyph->rect.y + first->glyph->rect.height)) <= merge_dy_deg * deg;
            const bool same_height =
                std::abs(item.glyph->rect.height - first->glyph->rect.height) <=
                merge_dh_ratio * first->glyph->rect.height;
            if (near && same_bottom && same_height) {
                tokens.back().push_back(&item);
                continue;
            }
        }
        tokens.push_back({&item});
    }
    int best_value = 0;
    float best_score = 0.0f;
    for (const auto& token : tokens) {
        if (static_cast<int>(token.size()) > kCountMaxDigits) {
            continue;
        }
        bool all_read = true;
        std::string text;
        float min_score = 1.0f;
        for (const CountGlyph* item : token) {
            if (!item->match.accepted) {
                all_read = false;
                break;
            }
            text.push_back(static_cast<char>('0' + item->match.digit));
            min_score = std::min(min_score, static_cast<float>(item->match.score));
        }
        if (!all_read || text.empty() || (text.size() > 1 && text.front() == '0')) {
            continue;
        }
        const auto value = parse_decimal(text);
        if (value.has_value() && *value >= 2 && *value > best_value) {
            best_value = *value;
            best_score = min_score;
        }
    }
    if (best_value > 0 && best_score >= static_cast<float>(c.digit_accept)) {
        reading.count = best_value;
        reading.score = best_score;
    }
    return reading;
}

} // namespace aiaomr::skeleton::detail::printed
