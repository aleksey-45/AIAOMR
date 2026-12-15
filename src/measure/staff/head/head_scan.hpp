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
    // 命中的模板椭圆（全轴长，deg）；review 用它画椭圆。
    double template_width_deg{0};
    double template_height_deg{0};
    double aspect{0};
    // 诊断：候选生成用的 raw NCC 与复核用的加权 ZNCC（raw 通过时 weighted_ncc 为 0）。
    double raw_ncc{0.0};
    double weighted_ncc{0.0};
    bool rescued{false};   // WZNCC/几何回退救援路径（dump 诊断用）
    // B6：该候选的 rescue/override 规则评估（只观测）；由 refine_noteheads 回填 accepted 后
    // 写入 StaffSymbols.decision_trace。
    std::vector<DecisionTrace> traces;

    NoteHeadFill fill_kind{NoteHeadFill::kFilled};
};

// 模板扫描各段耗时（ms）与候选计数，只用于性能观测。
struct HeadScanStats {
    double prefilter_ms{0.0};        // 内容 bbox（findNonZero + boundingRect）
    double solid_ms{0.0};            // 实心符头模板 matchTemplate
    double hollow_small_ms{0.0};     // 小号空心模板 matchTemplate
    double hollow_large_ms{0.0};     // 大号空心模板 matchTemplate
    double candidates_ms{0.0};       // 命中点复核（补洞/覆盖率/实心度/局部极大）
    int thresholded{0};              // 过 NCC 阈值的候选点（按模板累加）
    int local_max{0};                // 通过稀疏局部极大与边界检查的点
    int verified{0};                 // 通过 ink_fraction 进入复核的点
    int hollow_checked{0};           // 进入空心判定的点
};

// stats/scratch 可为空；非空时累加模板族匹配耗时与候选计数，并复用椭圆 mask。
// staff_lines 是当前裁片的五线谱线 y 坐标（页局部）；外圈白环检查会跳过这些行。
// trace 非空时收集被拒候选的 rescue/override 评估（B6 只观测）；通过复核的候选 trace 挂在
// RawNoteHead.traces 上，由 refine_noteheads 决定 accepted 并写入 StaffSymbols。
std::vector<RawNoteHead> find_template_noteheads(
    const cv::Mat& ink, const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
    const StaffSymbolOptions::NoteHeads& options, HeadScanStats* stats = nullptr,
    HeadScanScratch* scratch = nullptr, const cv::Mat* ring_exemption = nullptr, int cell = 0,
    std::vector<DecisionTrace>* trace = nullptr);

}  // namespace aiaomr::measure::detail::headscan
