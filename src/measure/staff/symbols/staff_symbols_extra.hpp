#pragma once

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"
#include "../../internal/dot_scan.hpp"

// staff_symbols.cpp 之外的辅助：小节内临时记号/附点接线，以及多行系统合并时的偏移。
// 只允许 src/measure/staff/ 内 include。

namespace aiaomr::measure::detail::staff {

// 复用预处理字形墨图的附点入口（marks/dot_scan.cpp 实现）。
std::vector<DotCandidate> collect_dot_candidates_from_ink(const cv::Mat& glyph_ink, double deg,
                                                          const StaffSymbolOptions::Dots& options);
void detect_dots(std::vector<DotCandidate> candidates, double deg, std::vector<NoteHead>& noteheads,
                 const std::vector<Stem>& stems, const StaffSymbolOptions::Dots& options,
                 std::vector<DotMark>& dots);

// 在符头/符干/横梁/符尾完成之后调用：把预处理阶段找到的 ♯/♭/♮ 关联到符头，
// 并识别附点，写回 symbols。
void detect_measure_signatures(const cv::Mat& dot_glyph_ink, double deg,
                               const StaffSymbolOptions& options, StaffSymbols& symbols,
                               const std::vector<Accidental>& glyphs);

// 符头收紧与实心/空心复核：候选框可能带紧贴的 ♭/符干；按最大连通块收紧，
// 并用“去掉谱线行的墨迹填充率”修正被 ♭ 假洞误判的空心。返回 false=扁横条/♭形，拒收。
bool refine_head(const cv::Mat& ink_full, const std::vector<float>& staff_lines, double deg,
                 NoteHead& head);

} // namespace aiaomr::measure::detail::staff
