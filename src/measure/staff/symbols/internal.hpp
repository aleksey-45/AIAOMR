#pragma once

// staff_symbols.cpp 拆分后的内部接线：预处理产物与跨 TU 步骤声明。
// 只允许 src/measure/staff/ 内 include。

#include <vector>

#include <opencv2/core.hpp>

#include "../head/head_scan.hpp"
#include "../staff_grid.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 预处理产物：浮点/二值/富墨三张图 + 临时记号字形 + 符头白环豁免区（符干/梁段共用）。
struct StaffInk {
    cv::Mat ink_float;
    cv::Mat ink_full;
    cv::Mat ink_rich;
    cv::Mat line_mask;     // ink_full 的纯谱线像素（预处理建一次，符头/符尾/记号共用）
    cv::Mat dot_glyph_ink; // ink_rich 去纯谱线后的字形墨图（临时记号/附点共用，附点侧只读）
    cv::Mat ring_exemption;
    std::vector<Accidental> accidental_glyphs;
};

// 灰度化 + 拍号排除区 + 临时记号字形检测；preprocess 耗时写回 result.timings。
StaffInk prepare_staff_ink(const skeleton::MeasureInput& crop, const common::Image& staff_image,
                           double deg, const StaffSymbolOptions& options, StaffSymbols& result);

// 模板扫描原始候选 → 线/间吸附、谱线外放宽、去重、排序、形状精修、裁片顶缘残片过滤；
// 被拒候选与救援分数写 result.evidence。调用方需先确认 grid.y 非空。
std::vector<NoteHead> refine_noteheads(const skeleton::MeasureInput& crop, double deg,
                                       const cv::Mat& ink_full,
                                       const std::vector<headscan::RawNoteHead>& raw,
                                       const NoteGrid& grid, const StaffSymbolOptions& options,
                                       StaffSymbols& result);

// 符头完成之后的符干/梁/符尾/临时记号/附点/连音弧；只消费 StaffInk，不再碰预处理。
void read_stems_and_marks(const skeleton::MeasureInput& crop, double deg,
                          const StaffSymbolOptions& options, const StaffInk& ink,
                          StaffSymbols& result);

// 多行系统（如 staff+staff）：逐 staff 行读符号，再把框换算回裁片坐标合并。
common::Result<StaffSymbols> merge_staff_rows(const skeleton::MeasureInput& crop,
                                              const StaffSymbolOptions& options);

} // namespace aiaomr::measure::detail::staff
