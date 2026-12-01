#include "printed/internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

// 多小节休止计数入口：仅在粗条证据成立后读计数大字（见 count_bar.cpp）。

namespace aiaomr::skeleton::detail::printed {

CountReading read_count_digit(const Gray& gray, double cut, const SystemCore& system,
                              const common::Rect& box, bool video_scale,
                              const SkeletonThresholds& thresholds) {
    CountReading reading;
    const SkeletonThresholds::Count& c = thresholds.count;
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const int y0 = static_cast<int>(std::lround(staff_top - c.band_up_deg * deg));
    const int y1 = static_cast<int>(std::lround(staff_top - c.band_bottom_deg * deg));
    // V：用更严的分段阈值把浅色播放头/高亮边当"无证据"（见 video_cut_ratio）。
    const double segment_cut = video_scale ? cut * c.video_cut_ratio : cut;
    std::vector<Glyph> glyphs = component_glyphs(gray, segment_cut, y0, y1, box.x, box.x1(),
                                                 system.staff_lines, thresholds);
    if (glyphs.empty()) {
        return reading;
    }
    const int band_bottom = std::clamp(y1, 0, gray.height);
    struct CountGlyph {
        const Glyph* glyph{nullptr};
        DigitMatch match;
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
        item.match = match_count_glyph(glyph, video_scale, thresholds);
        if (item.match.digit >= 0) {
            reading.shape_seen = true;
            reading.candidate_rects.push_back(glyph.rect);
        }
        marked.push_back(item);
    }
    // 两位计数（如 16/12）按底边/字高一致合并；P 页计数都是单字，不受影响。
    const double merge_gap_deg = video_scale ? c.video_merge_gap_deg : c.merge_gap_deg;
    const double merge_dy_deg = video_scale ? c.video_merge_dy_deg : c.merge_dy_deg;
    const double merge_dh_ratio = video_scale ? c.video_merge_dh_ratio : c.merge_dh_ratio;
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
        if (static_cast<int>(token.size()) > c.max_digits) {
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
            min_score = std::min(min_score, item->match.score);
        }
        if (!all_read || text.empty() || (text.size() > 1 && text.front() == '0')) {
            continue;
        }
        const int value = std::stoi(text);
        if (value >= 2 && value > best_value) {
            best_value = value;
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
