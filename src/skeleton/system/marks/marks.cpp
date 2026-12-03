#include "marks.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

// S3 结构记号编排：detect_structure_marks 只做校验、文字带构建与三族调用，
// 判定细节在 marks_barlines.cpp / marks_ending.cpp / marks_navigation.cpp。
// 调用顺序 = 原单文件内的检测顺序（barline → xN → ending → 导航 warning），行为不变。

namespace aiaomr::skeleton::detail {

StructureMarks detect_structure_marks(const Gray& gray, const SystemCore& system,
                                      const std::vector<common::Rect>& boxes, double cut,
                                      const SkeletonThresholds& thresholds) {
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
    const int text_y0 = static_cast<int>(
        std::lround(staff_top - thresholds.marks.text_band_up_deg * deg));
    const int text_y1 = static_cast<int>(
        std::lround(staff_top - thresholds.marks.text_band_gap_deg * deg));
    const int text_x1 =
        std::min(gray.width, scan_x1 + static_cast<int>(std::lround(3.0 * deg)));
    const InkBand text_band = ink_band(gray, cut, scan_x0, text_y0, text_x1, text_y1);
    const std::vector<GlyphComponent> glyphs = text_glyphs(text_band, deg, thresholds);
    const std::vector<std::vector<GlyphComponent>> tokens = tokenize(glyphs, deg, thresholds);

    detect_repeats(text_band, tokens, boxes, deg, thresholds, marks);
    detect_endings(text_band, glyphs, boxes, staff_top, deg, thresholds, marks);
    detect_navigation_candidates(text_band, tokens, boxes, deg, thresholds, marks);
    return marks;
}

}  // namespace aiaomr::skeleton::detail
