#include "marks.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

// S3 ending/volta 记号族：细长水平括号 + 两端向下短钩 + 括号左上 pass 数字三样证据齐全才记录；
// 符梁/多小节休止粗条只满足其中一两条，因此宁可不报也不产假阳性。

namespace aiaomr::skeleton::detail {
namespace {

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

}  // namespace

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
            component.width < thresholds.marks.ending_bracket_min_thin_ratio *
                                  std::max(1, component.height)) {
            continue;
        }
        const double center_y =
            static_cast<double>(text_band.origin_y) + component.y + component.height / 2.0;
        if (staff_top - center_y < thresholds.marks.ending_bracket_min_lift_deg * deg) {
            continue;   // 贴近谱线顶的细长横条是符梁，不是 volta 括号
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
        const int pass_x1 = left_x + static_cast<int>(
                                         std::lround(thresholds.marks.ending_pass_search_deg *
                                                     deg));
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
            continue;   // 括号 + 钩有了但 pass 读不出：不猜、不产 ending
        }
        marks.endings.push_back({from_box, to_box, pass});
    }
}

}  // namespace aiaomr::skeleton::detail
