#pragma once

// S3 结构记号内部拆分的编排头：产品入口 detect_structure_marks（声明在 internal.hpp）留在
// marks.cpp，barline+repeat / ending / navigation 三族各一个 TU；本头只放族函数声明，
// 共用工具见 ../common.hpp。
//
// detect_structure_marks 的 box 语义（api 层映射 measure 用）：
// - BarlineHit{box} = box 右缘处的物理小节线；single/double/final/repeatEnd 的 measure
//   就是该 box 的显示格。|: 被 measure_split 合成到系统首格内部时（P 三曲均如此），
//   box = 反复段首格；只有 |: 恰在分格边界时 box 才表示“边界左侧格”（api 需 +1，P 未出现）。
// - RepeatHit{box} = 反复终止格（读不到终止格时退化为系统末格），times=0 表示有字形但次数不可读。
// - EndingHit 的 from/to 是显示格范围（左闭右闭），pass=0 表示不可读（当前实现要求 pass
//   可读才记录）。

#include "../common.hpp"

#include "../../internal/structure_marks.hpp"

namespace aiaomr::skeleton::detail {

// 1) 全系统竖线 → 线簇 → 每个 box 左/右缘的 BarlineHit；追加到 marks.barlines 并稳定排序。
//    只额外追加 repeat_start_at_system_end warning，不改其它字段。
//    前置条件同 detect_structure_marks：staff_lines>=2、boxes 非空、deg>0。
void detect_barlines(const Gray& gray, const SystemCore& system,
                     const std::vector<common::Rect>& boxes, double cut,
                     const SkeletonThresholds& thresholds, StructureMarks& marks);

// 2) 谱表上方文字带读 xN 次数，记到反复终止格（无则系统末格）；追加到 marks.repeats。
void detect_repeats(const InkBand& text_band,
                    const std::vector<std::vector<GlyphComponent>>& tokens,
                    const std::vector<common::Rect>& boxes, double deg,
                    const SkeletonThresholds& thresholds, StructureMarks& marks);

// 3) ending/volta：细长括号 + 两端下钩 + 左上 pass 数字三证齐全才追加 EndingHit。
// band_components=文字带未筛选连通域（括号形状用），glyphs=按字号筛过的字形（pass 数字用）。
void detect_endings(const InkBand& text_band, const std::vector<GlyphComponent>& glyphs,
                    const std::vector<GlyphComponent>& band_components,
                    const std::vector<common::Rect>& boxes, double staff_top, double deg,
                    const SkeletonThresholds& thresholds, StructureMarks& marks);

// 4) 导航候选：只追加 navigation_candidate warning，不硬猜。
void detect_navigation_candidates(
    const InkBand& text_band, const std::vector<std::vector<GlyphComponent>>& tokens,
    const std::vector<common::Rect>& boxes, double deg,
    const SkeletonThresholds& thresholds, StructureMarks& marks);

}  // namespace aiaomr::skeleton::detail
