#pragma once

// measure/staff 内部：符头模板扫描分段实现的共享类型、阈值常量与 B1 决策表接口。
// 只在 head_*.cpp 间使用，只允许 src/measure/staff/ 内 include。

#include <array>
#include <cstddef>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"
#include "head_scan.hpp"
#include "head_templates.hpp"

namespace aiaomr::measure::detail::headscan {

// 空心头验收：洞面积/椭圆面积区间 + 覆盖了下限。BLSME half frame（1.32×0.96）下实测
// 洞占比：half 原型 .41–.67、真实页 half .32–.41；whole 原型 .41–.55、真实页 .38。
// 上限 .72/.60（旧 .62/.48 为旧合成 frame 标定）；洞面积=最多两块被墨围住白洞之和。
inline constexpr double kHalfHoleRatioMin = 0.25;
inline constexpr double kHalfHoleRatioMax = 0.72;
inline constexpr double kWholeHoleRatioMin = 0.20;
inline constexpr double kWholeHoleRatioMax = 0.60;
// BLSME half frame（1.32×0.96）实测真实页 half 覆盖率 .72–.87；旧 frame（1.419×.985）为
// .74–.78，旧 .80 门会把大多 half 漏掉。硬门 .70 覆盖全部实测真头。
inline constexpr double kHollowCoverageMin = 0.70;
// 家族 NCC 门：复核 prototype_score（该类 2 个 BLSME verifier 原型的 max NCC）。
// 实心 0.72 / 空心 0.55 先沿用旧门（BLSME 阈值待 dev/C3 measured 后重标）；
// 后面还有洞比例/覆盖率/形状闸兜底。
inline constexpr double kSolidNccMin = 0.72;
inline constexpr double kHollowNccMin = 0.55;
// proposal 初筛低门（按类；只召回，接受/拒绝由决策表）：比复核入口低 .05–.10 留跨 verifier
// 余量（outlier 字体 proposal0 可能偏弱而 verifier1 更强：Leland whole / Engraver half）。
// 统一入口分 −.05 余量：solid .53（内部墨扩展入口 .58）、half .50（raw 门 .55）、whole
// .35（几何入口 .40）。
inline constexpr double kProposalSolidNccMin = 0.53;
inline constexpr double kProposalHalfNccMin = 0.50;
inline constexpr double kProposalWholeNccMin = 0.35;
// 细/淡空心头兜底：覆盖率 [0.68,0.70)（当前实测无样本落在该带，仅保守兜底）且主洞是干净
// 椭圆环才放行；梁隙/旗湾形状不满足（实测干净环 aspect 1.31–2.00、circularity .66–.73）。
inline constexpr double kHollowCoverageCheckMin = 0.68;
inline constexpr double kHollowShapeAspectMax = 2.2;
inline constexpr double kHollowShapeCircularityMin = 0.65;
// 梁间/梁端白隙的主洞是细长条/碎边（aspect 3–5、circularity 0.3–0.45）。
inline constexpr double kHollowMaxHoleAspect = 3.0;
inline constexpr double kHollowMinHoleCircularity = 0.55;
// 加权 ZNCC 权重：WZNCC 保留为 off-staff 证据与诊断，不再作为实心/空心的独立放行分支
// （B6-2 净删）。谱线行在 WZNCC 内降权到 0.25。
inline constexpr double kWzLineWeight = 0.25;
// 实心内部墨检查（head.check.solid_interior）：prototype_score≥0.58 且 frame 椭圆内部
// 实心墨≥0.85；离谱线弱匹配（分数更低）只按主族门判定，无独立放行路径。
inline constexpr double kSolidCheckNccMin = 0.58;
inline constexpr double kSolidInteriorInkMin = 0.85;
// 空心几何检查入口：prototype_score≥0.40 的空心候选进入 whole_note_geometry 检查。
inline constexpr double kHollowGeometryCheckNccMin = 0.40;
inline constexpr double kHollowCheckMinMeasuredAspect = 1.2;
inline constexpr double kHollowCheckMaxMeasuredAspect = 2.6;
// 进入内部墨检查的候选外圈白环会被附着墨迹占一部分，用更松下限；WZNCC 已负责结构判断。
inline constexpr double kSolidCheckRingWhiteMin = 0.30;
// 进入内部墨检查的候选还必须满足“横向两侧是白纸”：横梁是横向实心带，梁端/梁体的左右两侧都被墨占满
// （yuai M44 的厚梁端头：左 0.67/右 0.52），而真符头两侧是白纸（实测 0.76-1.00）。
// 纵向（上/下）不放：符干、符尾、连音弧都长在上下两侧。
inline constexpr double kSolidCheckRingHorizontalWhiteMin = 0.70;
// 视频全音符环：带连音弧/低清时 raw NCC 可落到 0.52–0.55，WZNCC 也低，但几何仍是
// 干净的大椭圆环。仅对 HollowLarge 保留一条几何检查（入口：raw≥kHollowGeometryCheckNccMin）：
// 覆盖率、洞比例、实测宽高比、洞圆度与相对洞心偏移同时满足才收，避免把梁间白隙/休止钩当全音符。
inline constexpr double kWholeNoteGeometryMinCoverage = 0.82;
inline constexpr double kWholeNoteGeometryMinHoleRatio = 0.18;
inline constexpr double kWholeNoteGeometryMinCircularity = 0.65;
// 相对头宽的偏移上限；不再叠加固定 px 下限（窄符头也按比例判）。
inline constexpr double kWholeNoteGeometryMaxCentroidFraction = 0.10;

// 模板命中点（复核后的候选；字段顺序/类型与旧实现一致，输出只经由 RawNoteHead）。
struct Hit {
    float cx{0};
    float cy{0};
    float score{0};          // 验收分：实心=NCC，空心=coverage
    float ncc{0};            // 复核 prototype_score（2 个 verifier 原型 max NCC；排序/去重键）
    float angle_deg{0};      // 类 frame 角（stem 锚点/audit/review）
    float template_width{0}; // 类 frame 椭圆全轴长（deg），不是匹配图尺寸
    float template_height{0};
    bool hollow{false};
    bool extended{false};
    int width{0};
    int height{0};
    float weighted_ncc{0};
    cv::Rect wz_patch;                 // 延迟 WZNCC 的 patch（accepted 后按需在 refine 计算）
    int wz_template{-1};               // templates 下标（2*group+best_index）
    std::vector<DecisionTrace> traces; // B6：该候选的检查/placement 评估（只观测）
};

// 复核失败候选的重核提示：仅当“邻头豁免/和弦成员”可能改变结论时 retry 才有意义；
// influence 是重核会读取 exemption 的区域（ring 窗口 ∪ patch ∪ 和弦邻接窗口 ∪ 中心）。
// retry 循环只在 occluder 掩码（本轮已接受/暂定头椭圆）与 influence 有交集时复核。
struct RetryHint {
    bool possible{false};
    // 该失败候选每次被（原实现）重核时是否会计入 stats.hollow_checked（空心且 raw>=几何入口门）：
    // 剪掉复核调用时必须补记这个计数，保证 staff.done.counts 与基线一致。
    bool hollow_checked{false};
    cv::Rect influence;
};

// 单个候选的复核上下文：只读输入 + 可复用缓冲。masks 始终存在（无外部 scratch 时用本格局部）。
struct CandidateContext {
    const cv::Mat& ink;
    const cv::Mat& binary;
    const cv::Mat& line_mask;
    const cv::Mat* ring_exemption;
    const std::vector<float>& staff_lines;
    const StaffSymbolOptions::NoteHeads& options;
    double deg;
    HeadScanStats* stats;
    HeadScanScratch& masks;
    cv::Mat& filled_buf;
    cv::Mat& white_buf;
    cv::Mat& white_inside_buf;
    cv::Mat& inside_ink_buf;
    std::vector<cv::Point>& ink_points;
    int cell{0};                                // B6 trace 的显示格 index
    std::vector<DecisionTrace>* trace{nullptr}; // B6 trace 收集器；空=不记录
};

// B1：OCVDE 决策表（固定表；一次执行、不短路）。规则元数据在 decision.cpp。
// checks 保留全部具名检查行；后置 gate 由同一次观察求值并进入 Decision。
enum class HeadRule : std::size_t {
    kFamilyNcc = 0,        // 族硬门：raw NCC
    kSolidInterior,        // check：实心内部实心墨
    kHollowCoverageNarrow, // check：空心覆盖率窄带
    kWholeNoteGeometry,    // check：HollowLarge 几何检查
    kCount,
};

// Observation/Candidate：候选只描述观察（测到的量），不带接受/拒绝结论。
struct HeadObservation {
    TemplateGroup group{TemplateGroup::kSolid};
    bool hollow_family{false};
    double raw_ncc{0.0};      // 复核 prototype_score：该类 2 个 verifier 原型的 max NCC
    double interior_ink{0.0}; // 实心族：模板椭圆内实心墨占比
    bool off_staff_position{false};
    double coverage{0.0};       // 空心族：填洞覆盖率
    double hole_ratio{0.0};     // 空心族：洞面积 / 模板椭圆面积
    HollowHoleStats hole_stats; // 空心族：最大洞形状
    int measured_width{0};
    int measured_height{0};
    double measured_cx{0.0};
    double measured_cy{0.0};
    bool solid_shape_ok{true};   // 实心凸包实心度门（solid_enough）
    bool ring_position_ok{true}; // 中心不在临时记号豁免区
    // 和弦成员结构证据（被已接受实心邻头上下夹住、框重叠/错位 ≤ 一个头宽）：只放宽
    // solid_extended 的横向侧白门（邻头/共享符干占了两侧白）；raw/interior/shape/ring 门不变。
    bool chord_member{false};
    double ring_white_ratio{1.0}; // 外圈白比例；尺寸过小/样本不足时按门豁免记 1.0
    double ring_side_min{1.0};    // 左右两侧白比例较小值（实心检查横向白门）
    double ring_side_max{1.0};    // 左右两侧白比例较大值（诊断）
};

// 一行具名检查：rule_id/score/threshold/passed/reason + 是否写 B6 trace（保留规则）。
struct RuleCheck {
    const char* rule_id{""};
    const char* rule{""};
    const char* evidence{""};
    const char* check_kind{""};
    double score{0.0};
    double threshold{0.0};
    bool passed{false};
    bool trace{false};
    const char* reason{""};
};

// Decision：全部检查行汇总后的最终结论（accept / extension / reject + rule_id/reason）。
struct HeadDecision {
    std::array<RuleCheck, static_cast<std::size_t>(HeadRule::kCount)> checks;
    bool accepted{false};
    bool extended{false};
    bool hollow{false};
    const char* rule_id{""};
    const char* reason{""};
};

// 检查状态（决策表与观察阶段共用同一份谓词，不保留第二份判定逻辑）。
struct HeadCheckState {
    bool raw_pass{false};
    bool solid_interior{false};
    bool solid_extended{false};
    bool hollow_extended{false};
};

HeadCheckState head_check_state(const HeadObservation& observation);

// B1：对一份观察执行完整决策表（不短路），返回全部检查行与最终 Decision。
HeadDecision evaluate_head(const HeadObservation& observation,
                           const StaffSymbolOptions::NoteHeads& options);

// 保留规则的 trace 行（accepted=false，由 staff.symbols 按最终存活回填）。
DecisionTrace head_trace(const RuleCheck& check, std::string_view target, int cell,
                         const common::Rect& box);

// staff.symbols 的网格容差与离谱线 placement（head.placement.offstaff_tolerance）。
struct PlacementDecision {
    double tolerance_deg{0.0};
    bool accepted{false};
    bool placement_passed{false};
    const char* rule_id{""};
    const char* reason{""};
    RuleCheck placement_check;
};

PlacementDecision evaluate_head_placement(double distance_deg, int grid_step, double gap_deg,
                                          double weighted_ncc,
                                          const StaffSymbolOptions::NoteHeads& options);

// 候选附近 ±2px 局部对齐后取最大 WZNCC（分数公式见 ../wzncc.hpp 的共享核心）。
double weighted_zncc_best(const cv::Mat& ink, const cv::Mat& templ_image, const cv::Mat& weight,
                          const cv::Mat& line_mask, const cv::Rect& patch_rect, double line_weight);

// 掩码 ZNCC：只在 exclusion==0 的像素（相邻已接受符头椭圆之外）上算原型相关（和弦重核）。
double masked_zncc(const cv::Mat& patch, const cv::Mat& templ_image, const cv::Mat& exclusion);

// 模板椭圆内部实心墨占比（实心内部墨检查共用）。
double solid_interior_ink_ratio(const cv::Mat& binary, const cv::Rect& patch_rect,
                                const HeadTemplate& templ, double deg);

// 实心形状门：只看 frame 椭圆内墨迹的凸包实心度；空/低墨椭圆与实心度 <0.62 都拒绝。
bool solid_enough(const cv::Mat& binary, const cv::Rect& patch_rect, const HeadFrame& frame,
                  double deg);

// 白环四侧白比例（左/右/上/下，按符头主轴旋转后分侧）。
struct RingSides {
    double white[4]{1.0, 1.0, 1.0, 1.0};
};

// 符头外圈白环：排除谱线行与临时记号豁免区后的白像素占比（跳过四侧统计由 sides 带出）；
// 尺寸过小或总样本 <20 时按旧实现放行并返回 1.0。
double outer_ring_white_ratio(const cv::Mat& binary, const cv::Mat& line_mask,
                              const cv::Mat* exemption, double cx, double cy, double width,
                              double height, double angle_deg, double scale, RingSides* sides);

// 复核一个 NCC 命中点；通过时填 *hit（观察→决策表→trace→Hit）。
// templates 为 templates_for_deg 的 6 原型；group 决定 verifier 原型对 [2g, 2g+1]。
// ring_exemption 非空时替换白环豁免区（和弦重核：已接受邻头的椭圆算符头本体，不算外侧墨迹）。
// decision_out 非空时写回本次复核的最终决策（拒绝原因供重核判断“只差白环”）。
// chord_member 为真时按和弦成员复核：只放宽 solid_extended 横向侧白门，其余门不变。
bool verify_candidate(const CandidateContext& context, const std::vector<HeadTemplate>& templates,
                      TemplateGroup group, const cv::Rect& patch_rect, Hit* hit,
                      const cv::Mat* ring_exemption = nullptr, HeadDecision* decision_out = nullptr,
                      bool chord_member = false, RetryHint* retry_hint = nullptr);

// 模板族 → 目标类别名（notehead.filled / notehead.hollow_small / notehead.hollow_large）。
std::string_view target_name(TemplateGroup group);

// 空心候选的补洞/覆盖率/实际头尺寸测量（对所有空心候选测量，统计口径仍在调用方保持）。
void measure_hollow_geometry(const CandidateContext& context, const HeadTemplate& head_template,
                             const cv::Rect& patch_rect, HeadObservation& observation);

} // namespace aiaomr::measure::detail::headscan
