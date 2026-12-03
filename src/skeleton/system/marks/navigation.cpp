#include "marks.hpp"

#include <cmath>
#include <cstddef>
#include <vector>

// S3 导航记号族：Segno/Coda 形状模板与 Fine/D.C./D.S. 文字模板在本轮语料里没有样本，
// 为守住"零假阳性"，检测器只记录候选并给 warning；命中模板后才能升级为 NavigationHit。

namespace aiaomr::skeleton::detail {

void detect_navigation_candidates(
    const InkBand& text_band, const std::vector<std::vector<GlyphComponent>>& tokens,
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
            if (std::abs(token_x0 - box.x) <=
                thresholds.marks.printed_anchor_exclude_deg * deg) {
                near_box_anchor = true;
                break;
            }
        }
        if (near_box_anchor) {
            continue;
        }
        marks.warnings.push_back({"navigation_candidate",
                                  "text token above staff is not a known navigation glyph; "
                                  "no template match, recorded as warning only",
                                  common::Rect{token_x0, text_band.origin_y,
                                               token_x1 - token_x0, text_band.height}});
    }
}

}  // namespace aiaomr::skeleton::detail
