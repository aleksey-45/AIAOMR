#pragma once

// measure 残差墨迹审计的内部类型与跨 TU 接口（不对外暴露）：
//   audit.cpp        编排 + warning 组装（audit_measure）
//   audit_frame.cpp  行线/子图偏移并入 crop.image 坐标
//   audit_masks.cpp  四通道 mask 构建（hard/soft/symbol/ui/header）
//   audit_metrics.cpp 残差像素、mask 覆盖率与归一化指标
// 内部头，只允许 src/measure/ 内 include。

#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../internal/evidence_semantics.hpp"

namespace aiaomr::measure::detail {

// 标定常量（mask 精修版；单位 deg = 谱线间距，px 为像素）。
constexpr double kBorderMarginDeg = 0.1;     // 图像边界硬 mask 宽度（deg 归一化）
constexpr double kSoftLineBandPx = 2.0;      // 线中心两侧软带半径（降权，不删除）
constexpr double kContentZoneStaffDeg = 1.6; // 谱表上下扩展：有效字形行区带
constexpr double kContentZoneTabDeg = 1.5;   // TAB 行区上下扩展（有效字形行区带）
// beam 形状 mask 的膨胀 = 线宽比例（替代固定 px pad/尾部延长）。
constexpr double kBeamMaskPadDeg = 0.1;
// mask 覆盖异常阈值（发给 mask_blindspot）。
constexpr double kMaskSuspiciousSymbolRatio = 0.60;
constexpr double kMaskSuspiciousTotalRatio = 0.90;

// mask 四通道（见 docs/archive/plan/20261129mask_refine_plan.md §3）：
//   hard_structure：谱线/TAB 弦线中心 ±1px、图像边界、已知 barline 窄条（必须 mask）；
//   soft_structure：线宽带/符干/beam 邻域（只做降权，不删除像素）；
//   symbol_shape  ：已检出符号的精确形状（不是整块 bbox）；
//   ui/header     ：饱和彩色 UI + skeleton 给出的排除区（局部，不整块）。
struct AuditMasks {
    cv::Mat hard_structure;
    cv::Mat soft_structure;
    cv::Mat symbol_shape;
    cv::Mat ui;
    cv::Mat header;
};

// 各通道占有效像素的比例。
struct MaskStats {
    double hard_ratio{0.0};
    double soft_ratio{0.0};
    double symbol_ratio{0.0};
    double ui_ratio{0.0};
    double header_ratio{0.0};
};

// 输出坐标帧（P0-14）：measure 不同子阶段的输出原点不同，audit 必须按帧换算一次：
//   - staff 符号：单 staff 行在 staff_input（staff_image / staff_local_box 裁片）帧；
//     多 staff 行（>1）合并后已在 crop.image 帧；
//   - rests：始终在 crop.image 帧（单行直接读 crop.image；多行逐行读取后已加 local_box）；
//   - TAB evidence：在 tab_input（tab_image / tab_local_box 裁片）帧。
// 偏移只在 audit 内加一次，mask 统一落在 crop.image 帧。
enum class MeasureFrame {
    kCropImage,  // 原点 = crop.image 左上角
    kStaffFrame, // 原点 = 单行 staff_input 子图左上角（需加 staff_local_box.x/y）
};

// 行线与各输出子图的坐标帧/偏移（行线已并入 crop.image 帧）。
struct CropFrame {
    std::vector<float> staff_lines; // crop.image 帧；多行时包含全部 staff 行的线
    std::vector<float> tab_lines;   // crop.image 帧；多行时包含全部 tab 行的线
    MeasureFrame symbols_frame{MeasureFrame::kCropImage};
    MeasureFrame rests_frame{MeasureFrame::kCropImage};
    int symbols_offset_x{0}; // 仅 symbols_frame=kStaffFrame 时非 0
    int symbols_offset_y{0};
    int rests_offset_x{0}; // rests_frame=kCropImage 时为 0（保留字段显式表达帧契约）
    int rests_offset_y{0};
    int tab_offset_x{0};
    int tab_offset_y{0};
};

// 行线并入 crop.image 坐标：有 rows 时按 rows[].local_box.y 平移（收集全部同类行）；
// 否则 fallback 到 crop.staff_lines/tab_lines 加 *_local_box.y。
CropFrame resolve_crop_frame(const skeleton::MeasureInput& crop);

// 已检出、且属于 TAB 内容的证据（数字/连音/闷音/滑音）；语义表与 evidence_semantics.hpp 同源。
inline bool is_tab_content_evidence(const Evidence& evidence) {
    return is_tab_content_kind(evidence.kind);
}

// 残差/覆盖率统计的中间量（warning 组装要复用像素数）。
struct CoverageStats {
    MaskStats mask_stats;
    int valid_pixels{0};
    int residual_pixels{0};
};

cv::Mat image_to_bgr(const common::Image& image);

// 四通道 mask 构建（含 L1：TAB evidence 与同列 ink 连通域并入 symbol_shape）。
AuditMasks build_audit_masks(const skeleton::MeasureInput& crop, const MeasureData& data,
                             const RestData& rests, const StaffSymbols& symbols,
                             const CropFrame& frame, const cv::Mat& bgr, const cv::Mat& ink,
                             double deg);

// 残差与覆盖率指标：填 audit.uncovered_ink_ratio / audit.metrics。
CoverageStats compute_coverage_metrics(const cv::Mat& ink, const AuditMasks& masks,
                                       const CropFrame& frame, const StaffSymbols& symbols,
                                       const RestData& rests, const MeasureData& data, double deg,
                                       CoverageAudit& audit);

// read_measure_cells 复用已为 rest 算好的 crop.image ink_rich（与 audit_measure 同语义）。
common::Result<CoverageAudit> audit_measure_with_ink(const skeleton::MeasureInput& crop,
                                                     const MeasureData& data, const RestData& rests,
                                                     const StaffSymbols& symbols,
                                                     const AuditOptions& options,
                                                     const cv::Mat& ink);

} // namespace aiaomr::measure::detail
