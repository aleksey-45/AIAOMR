#pragma once

// staff_symbols.cpp 拆分后的内部接线：预处理产物与跨 TU 步骤声明。
// 只允许 src/measure/staff/ 内 include。

#include <cstddef>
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
// ink_float/line_mask 只用于按需补算 off-staff placement / extended evidence 的加权 ZNCC
// （raw 候选在复核时已记下 patch/模板下标，on-grid 非 extended 候选不再需要）。
std::vector<NoteHead> refine_noteheads(const skeleton::MeasureInput& crop, double deg,
                                       const cv::Mat& ink_full, const cv::Mat& ink_float,
                                       const cv::Mat& line_mask,
                                       const std::vector<headscan::RawNoteHead>& raw,
                                       const NoteGrid& grid, const StaffSymbolOptions& options,
                                       StaffSymbols& result);

// 符头完成之后的符干/梁/符尾/临时记号/附点/连音弧；只消费 StaffInk，不再碰预处理。
// ink 按可变引用传入：符干/横梁/附点/clean 各自用完 ink_rich/ink_float/dot_glyph_ink/
// line_mask 后就地 release，避免这些整帧临时图拖到函数返回（并压着后续 marks 峰值）。
void read_stems_and_marks(const skeleton::MeasureInput& crop, double deg,
                          const StaffSymbolOptions& options, StaffInk& ink, StaffSymbols& result);

// 单行读取核心（T16）：crop 是单行裁片（legacy 整格单 staff 或 make_row_subcrop 的行子裁片）；
// 不读 crop.rows、不合并。staff 符号在 staff_input(crop) 帧（legacy=目标 staff 子图；行子裁片=
// 行图 row-local 帧）。image_override 非空时作为输入图（行子裁片直接引用 row_input 从
// row_images 取的行图，不再把行图深拷进 MeasureInput），crop 只提供元数据/线位/排除区。
common::Result<StaffSymbols>
read_staff_symbols_single(const skeleton::MeasureInput& crop, const StaffSymbolOptions& options,
                          const common::Image* image_override = nullptr);

// 逐行读取一个 kept staff 行（T16）：row 必须来自 crop.rows，row_index 为其在 crop.rows 的
// 下标（行图取 crop.row_images[row_index]，缺图按 local_box 现裁）；返回符号在该行 row-local
// 帧；不合并、不改其它行。失败原样返回 Error（阶段编排负责隔离非目标行）。
common::Result<StaffSymbols> read_staff_symbol_row(const skeleton::MeasureInput& crop,
                                                   const skeleton::MeasureRow& row,
                                                   std::size_t row_index,
                                                   const StaffSymbolOptions& options);

} // namespace aiaomr::measure::detail::staff
