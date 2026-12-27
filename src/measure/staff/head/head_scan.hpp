#pragma once

#include "head_templates.hpp"

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::headscan {

struct RawNoteHead {
    common::Rect box;
    float cx{0};
    float cy{0};
    double circularity{0};
    double width_deg{0};
    double height_deg{0};
    double angle_deg{0};
    // 命中类的几何 frame 椭圆（全轴长，deg；与匹配图解耦）；review 用它画椭圆。
    double template_width_deg{0};
    double template_height_deg{0};
    double aspect{0};
    // 诊断：复核 prototype_score（2 个 verifier 原型 max NCC）与 accepted 后测得的 WZNCC。
    double raw_ncc{0.0};
    double weighted_ncc{0.0};
    // 加权 ZNCC 延迟到按需（off-staff placement 或 extended evidence）再算：复核时只记
    // 命中原型下标与 patch；refine 用同一模板/权重/线掩码补算，数值与立即算逐位相同。
    cv::Rect wz_patch;
    int wz_template{-1};
    bool extended{false}; // B1 决策表扩展结果：raw 主门之外经具名检查放行（dump 诊断用）
    // B6：该候选的检查/placement 规则评估（只观测）；由 refine_noteheads 回填 accepted 后
    // 写入 StaffSymbols.decision_trace。
    std::vector<DecisionTrace> traces;

    NoteHeadFill fill_kind{NoteHeadFill::kFilled};
};

// 初筛/复核各段耗时（ms）与候选计数，只用于性能观测；模板计时按 3 个 proposal 类累加。
struct HeadScanStats {
    double prefilter_ms{0.0};        // 内容 bbox（findNonZero + boundingRect）
    double solid_ms{0.0};            // 实心 proposal matchTemplate
    double hollow_small_ms{0.0};     // 二分 proposal matchTemplate
    double hollow_large_ms{0.0};     // 全音符 proposal matchTemplate
    double candidates_ms{0.0};       // 命中点复核（补洞/覆盖率/实心度/局部极大）
    int thresholded{0};              // 过 NCC 阈值的候选点（按模板累加）
    int local_max{0};                // 通过稀疏局部极大与边界检查的点
    int verified{0};                 // 通过 ink_fraction 进入复核的点
    int hollow_checked{0};           // 进入空心判定的点
};

// stats/scratch 可为空；非空时累加模板族匹配耗时与候选计数，并复用椭圆 mask。
// staff_lines 是当前裁片的五线谱线 y 坐标（页局部）；外圈白环检查会跳过这些行。
// trace 非空时收集被拒候选的检查/placement 评估（B6 只观测）；通过复核的候选 trace 挂在
// RawNoteHead.traces 上，由 refine_noteheads 决定 accepted 并写入 StaffSymbols。
std::vector<RawNoteHead>
find_template_noteheads(const cv::Mat& ink, const cv::Mat& binary, const cv::Mat& line_mask,
                        double deg, const std::vector<float>& staff_lines,
                        const StaffSymbolOptions::NoteHeads& options,
                        HeadScanStats* stats = nullptr, HeadScanScratch* scratch = nullptr,
                        const cv::Mat* ring_exemption = nullptr, int cell = 0,
                        std::vector<DecisionTrace>* trace = nullptr);

}  // namespace aiaomr::measure::detail::headscan
