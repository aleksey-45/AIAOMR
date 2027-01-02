// measure 残差墨迹覆盖审计（mask 精修版，task-34）：检测完符号后统计“未被解释的墨迹”像素。
// v3 M5（task-80）：按用户决策只保留 mask/覆盖率统计，不再生成 uncovered candidate/site，
// 也不再做候选形状复核与 label/排序；audit.json 不输出候选字段。
//
// mask 四通道（见 docs/archive/plan/20261129mask_refine_plan.md §3）：
//   hard_structure：谱线/TAB 弦线中心 ±1px、图像边界、已知 barline 窄条（必须 mask）；
//   soft_structure：线宽带/符干/beam 邻域（只做降权，不删除像素）；
//   symbol_shape  ：已检出符号的精确形状（符头椭圆/符干线段/beam quad/符尾中心线/休止字形/
//                   附点/临时记号/连音弧/滑音折线/TAB 证据框/已接受 evidence），不是整块 bbox；
//   ui/header     ：饱和彩色 UI + skeleton 给出的排除区（局部，不整块）。
//
// 残差：不做全局长横/长竖形态学删除；只统计 residual 像素/连通域与 mask 覆盖率。
// 本 TU 只做 audit_measure 编排与 warning 组装；mask/指标细节见 audit_masks.cpp /
// audit_metrics.cpp，行线坐标解析在本 TU。
#include "aiaomr/measure/api.hpp"

#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/skeleton/api.hpp"

#include "../internal/image.hpp"
#include "../internal/row_frame.hpp"
#include "internal.hpp"

namespace aiaomr::measure {
namespace detail {

namespace {

using common::Rect;

// 行线并入 crop.image 坐标：有 rows 时按 rows[].local_box.y 平移并收集全部同类行
// （多行 staff/tab 都要进 hard mask）；否则 fallback 到 *_lines 加对应 local_box.y。
std::vector<float> lines_in_crop(const skeleton::MeasureInput& crop,
                                 const std::vector<float>& direct, skeleton::RowKind wanted,
                                 const std::optional<Rect>& local_box) {
    std::vector<float> lines;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (row.kind != wanted || row.lines.empty()) {
            continue;
        }
        const int offset = row.local_box.empty() ? 0 : row.local_box.y;
        for (const float line : row.lines) {
            lines.push_back(line + static_cast<float>(offset));
        }
    }
    if (lines.empty() && !direct.empty()) {
        const int offset = local_box.has_value() && !local_box->empty() ? local_box->y : 0;
        for (const float line : direct) {
            lines.push_back(line + static_cast<float>(offset));
        }
    }
    return lines;
}

} // namespace

CropFrame resolve_crop_frame(const skeleton::MeasureInput& crop) {
    const std::optional<Rect> staff_local =
        crop.staff_local_box.empty() ? std::nullopt : std::optional<Rect>(crop.staff_local_box);
    const std::optional<Rect> tab_local =
        crop.tab_local_box.empty() ? std::nullopt : std::optional<Rect>(crop.tab_local_box);
    CropFrame frame;
    frame.staff_lines =
        lines_in_crop(crop, crop.staff_lines, skeleton::RowKind::kStaff, staff_local);
    frame.tab_lines = lines_in_crop(crop, crop.tab_lines, skeleton::RowKind::kTab, tab_local);
    // T16：目标符号读自目标 staff 子图（legacy=staff_input；多行=目标行 row image），恒在
    // 目标 staff 子图帧；偏移=目标 staff_local_box 原点。多行不再合并到 crop.image 帧。
    if (staff_local.has_value()) {
        frame.symbols_frame = MeasureFrame::kStaffFrame;
        frame.symbols_offset_x = staff_local->x;
        frame.symbols_offset_y = staff_local->y;
    } else {
        frame.symbols_frame = MeasureFrame::kCropImage;
    }
    // rests 直接读 crop.image（多行目标行已平移回 crop.image 帧）。
    frame.rests_frame = MeasureFrame::kCropImage;
    // TAB evidence 在 tab_input（tab_image 或 tab_local_box 裁片）帧。
    frame.tab_offset_x = tab_local.has_value() ? tab_local->x : 0;
    frame.tab_offset_y = tab_local.has_value() ? tab_local->y : 0;
    return frame;
}

Result<CoverageAudit> audit_measure_from_ink(const skeleton::MeasureInput& crop,
                                             const MeasureData& data, const RestData& rests,
                                             const StaffSymbols& symbols,
                                             const AuditOptions& options,
                                             const cv::Mat* precomputed_ink) {
    CoverageAudit audit;
    audit.index = crop.index;
    if (crop.image.empty() || crop.deg <= 0.0f) {
        audit.warnings.push_back({"audit_unsupported",
                                  "residual audit skipped: empty crop or invalid deg",
                                  std::nullopt});
        return audit;
    }
    const double deg = crop.deg;

    // 输入坐标统一到 crop.image：行线并入裁片坐标，各子图偏移按 CropFrame 的帧标记只加一次。
    const detail::CropFrame frame = detail::resolve_crop_frame(crop);
    cv::Mat bgr = detail::image_to_bgr(crop.image);
    cv::Mat ink;
    if (precomputed_ink != nullptr) {
        // 调用方（read_measure_cells）已为 rest 算过同一张 crop.image 的 InkMasks：直接复用
        // ink_rich，不再重复 to_gray+Otsu+hysteresis。
        ink = *precomputed_ink;
    } else {
        ink = detail::make_ink_masks(detail::to_gray(crop.image)).ink_rich;
    }

    // 1) 四通道 mask；2) 残差像素与 mask 覆盖率指标（写入 audit）。
    detail::AuditMasks masks =
        detail::build_audit_masks(crop, data, rests, symbols, frame, bgr, ink, deg);
    detail::CoverageStats stats =
        detail::compute_coverage_metrics(ink, masks, frame, symbols, rests, data, deg, audit);

    // warning：只保留像素覆盖率类（uncovered_ink / mask_blindspot），无候选明细。
    if (audit.uncovered_ink_ratio >= options.min_uncovered_ratio) {
        audit.warnings.push_back({"uncovered_ink",
                                  "uncovered ink ratio " +
                                      std::to_string(audit.uncovered_ink_ratio) + " (" +
                                      std::to_string(stats.residual_pixels) + "/" +
                                      std::to_string(stats.valid_pixels) + " px)",
                                  std::nullopt});
    }
    bool mask_blindspot = stats.mask_stats.symbol_ratio > detail::kMaskSuspiciousSymbolRatio;
    if (stats.mask_stats.symbol_ratio + stats.mask_stats.hard_ratio + stats.mask_stats.ui_ratio +
            stats.mask_stats.header_ratio >
        detail::kMaskSuspiciousTotalRatio) {
        mask_blindspot = true;
    }
    if (mask_blindspot) {
        char message[192];
        std::snprintf(message, sizeof(message),
                      "mask coverage hard=%.3f soft=%.3f symbol=%.3f ui=%.3f header=%.3f",
                      stats.mask_stats.hard_ratio, stats.mask_stats.soft_ratio,
                      stats.mask_stats.symbol_ratio, stats.mask_stats.ui_ratio,
                      stats.mask_stats.header_ratio);
        audit.warnings.push_back({"mask_blindspot", message, std::nullopt});
    }
    return audit;
}

Result<CoverageAudit> audit_measure_with_ink(const skeleton::MeasureInput& crop,
                                             const MeasureData& data, const RestData& rests,
                                             const StaffSymbols& symbols,
                                             const AuditOptions& options, const cv::Mat& ink) {
    return audit_measure_from_ink(crop, data, rests, symbols, options, &ink);
}

} // namespace detail

Result<CoverageAudit> audit_measure(const skeleton::MeasureInput& crop, const MeasureData& data,
                                    const RestData& rests, const StaffSymbols& symbols,
                                    const AuditOptions& options) {
    return detail::audit_measure_from_ink(crop, data, rests, symbols, options, nullptr);
}

} // namespace aiaomr::measure
