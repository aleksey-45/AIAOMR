#pragma once

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

// 小节内临时记号（♯/♭/♮）：先找字形（供符头白环豁免），再关联符头输出。
// 只允许 src/measure/staff/ 内 include。

namespace aiaomr::measure::detail::staff {

// 预处理：整张 staff 图里找“像 ♯/♭/♮ 的字形”（不关联符头）。
// 结果只用于：① 符头检测时把字形区域从白环统计豁免；② 后续关联到符头。
// binary：原始二值墨（含谱线；模板已擦纯谱线像素，1px 容差评分）。
// glyph_ink：调用方已去掉纯谱线的字形墨图；这里借用同一张图就地擦细加线后做连通域，
// 返回前逐像素恢复（不 clone 整帧，调用方看到的图与传入时逐字节相同）。
// max_line_thickness_px：实测谱线厚度推导的竖向 run 上限（与擦纯谱线同一参数）。
std::vector<Accidental> find_accidental_glyphs(const cv::Mat& binary, cv::Mat& glyph_ink,
                                               double deg, int max_line_thickness_px,
                                               const StaffSymbolOptions::Accidentals& options);

// 把字形按“符头左侧 + 音高锚点”规则关联到符头；会写回 noteheads[].accidental。
void associate_accidentals(const std::vector<Accidental>& glyphs, double deg,
                           std::vector<NoteHead>& noteheads,
                           const StaffSymbolOptions::Accidentals& options,
                           std::vector<Accidental>& accidentals);

}  // namespace aiaomr::measure::detail::staff
