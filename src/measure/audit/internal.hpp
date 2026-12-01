#pragma once

// measure 残差墨迹审计的内部类型与跨 TU 接口（不对外暴露）：
//   audit.cpp        编排 + warning 组装（audit_measure / residual_guess_name）
//   audit_frame.cpp  行线/子图偏移并入 crop.image 坐标
//   audit_masks.cpp  四通道 mask 构建（hard/soft/symbol/ui/header）
//   audit_metrics.cpp 残差像素、mask 覆盖率与归一化指标
// 内部头，只允许 src/measure/ 内 include。

#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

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

// mask 四通道（见 docs/plan/20261129mask_refine_plan.md §3）：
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

// 各 mask 通道 / 内容墨迹（valid_region ∩ ink）的覆盖率；分母不含纸白。
MaskStats compute_mask_stats(const cv::Mat& ink, const cv::Mat& valid_region,
                             const AuditMasks& masks);

// 行线/子图偏移统一到 crop.image 坐标后的只读输入。
struct CropFrame {
    std::vector<float> staff_lines;
    std::vector<float> tab_lines;
    int staff_offset_x{0};
    int staff_offset_y{0};
    int tab_offset_x{0};
    int tab_offset_y{0};
};

// 行线并入 crop.image 坐标：优先 rows[].local_box，其次 *_local_box，最后原值。
CropFrame resolve_crop_frame(const skeleton::MeasureCrop& crop);

// 已检出、且属于 TAB 内容的证据（数字/连音/闷音/滑音）。
inline bool is_tab_content_evidence(const Evidence& evidence) {
    return evidence.kind == "tab_digit" || evidence.kind == "tab_tie" ||
           evidence.kind == "tab_mute" || evidence.kind == "tab_slide";
}

// 残差/覆盖率统计的中间量（warning 组装要复用像素数）。
struct CoverageStats {
    MaskStats mask_stats;
    int valid_pixels{0};
    int residual_pixels{0};
};

cv::Mat image_to_bgr(const common::Image& image);

// 四通道 mask 构建（含 L1：TAB evidence 与同列 ink 连通域并入 symbol_shape）。
AuditMasks build_audit_masks(const skeleton::MeasureCrop& crop, const MeasureData& data,
                             const RestData& rests, const StaffSymbols& symbols,
                             const CropFrame& frame, const cv::Mat& bgr, const cv::Mat& ink,
                             double deg);

// 残差与覆盖率指标：填 audit.uncovered_ink_ratio / audit.metrics。
CoverageStats compute_coverage_metrics(const cv::Mat& ink, const AuditMasks& masks,
                                       const CropFrame& frame, const StaffSymbols& symbols,
                                       const RestData& rests, const MeasureData& data, double deg,
                                       CoverageAudit& audit);

} // namespace aiaomr::measure::detail
