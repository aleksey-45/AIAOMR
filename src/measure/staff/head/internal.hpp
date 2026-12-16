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

// 空心头验收：洞面积占模板椭圆面积的比例区间（二分/全音符分别标定）+ 填洞后覆盖率下限。
// 二分下限取 0.25：理想环模板自身洞占比约 0.34，真实粗环二分（V 视频帧实测）跌到
// 0.27；旧值 0.35 会把粗环二分整类漏掉。洞面积是“最多两个被墨围住白洞”之和，
// 斜线把洞切成两半时两半都计入。
inline constexpr double kHalfHoleRatioMin = 0.25;
inline constexpr double kHalfHoleRatioMax = 0.62;
inline constexpr double kWholeHoleRatioMin = 0.20;
inline constexpr double kWholeHoleRatioMax = 0.48;
inline constexpr double kHollowCoverageMin = 0.80;
// 家族 NCC 门：实心椭圆模板 / 空心环模板。空心环 NCC 实测真值 p25≈0.73、med≈0.76，
// 取 0.55 作下限，后面还有洞比例/覆盖率/形状闸兜底。
inline constexpr double kSolidNccMin = 0.72;
inline constexpr double kHollowNccMin = 0.55;
// 细/淡空心头的填洞覆盖率会略低于硬门（实测 0.78–0.80）；只在这个 0.02 窄带里放宽，
// 并要求主洞形状是干净的椭圆环（梁隙/旗湾形状不满足，实测 aspect<=2.2、circularity>=0.68）。
inline constexpr double kHollowCoverageRescueMin = 0.78;
inline constexpr double kHollowShapeAspectMax = 2.2;
inline constexpr double kHollowShapeCircularityMin = 0.65;
// 梁间/梁端白隙的主洞是细长条/碎边（aspect 3–5、circularity 0.3–0.45）。
inline constexpr double kHollowMaxHoleAspect = 3.0;
inline constexpr double kHollowMinHoleCircularity = 0.55;
// 加权 ZNCC 权重：候选生成仍用 raw NCC 低门 0.35；WZNCC 保留为 off-staff 证据与诊断，
// 不再作为实心/空心救援的独立放行分支（B6-2 净删）。谱线行在 WZNCC 内降权到 0.25。
inline constexpr double kWzLineWeight = 0.25;
// 实心救援（两条保留路径）：内部墨要求 raw≥0.58 且椭圆内部实心墨≥0.85；离谱线要求
// raw≥0.42 且内部实心墨≥0.86。空心只救 0.40 以上的环候选，再叠覆盖率/形状/全音符几何闸。
inline constexpr double kSolidRescueNccMin = 0.58;
inline constexpr double kSolidInteriorInkMin = 0.85;
inline constexpr double kHollowGeometryRescueNccMin = 0.40;
// 谱线外符头救援：椭圆内部实心墨阈值（休止钩/梁端内部发白，过不了）。
inline constexpr double kOffStaffInteriorInkMin = 0.86;
inline constexpr double kHollowRescueMinMeasuredAspect = 1.2;
inline constexpr double kHollowRescueMaxMeasuredAspect = 2.6;
// 救援候选外圈白环会被附着墨迹占一部分，用更松下限；WZNCC 已负责结构判断。
inline constexpr double kSolidRescueRingWhiteMin = 0.30;
// 救援候选还必须满足“横向两侧是白纸”：横梁是横向实心带，梁端/梁体的左右两侧都被墨占满
// （yuai M44 的厚梁端头：左 0.67/右 0.52），而真符头两侧是白纸（实测 0.76-1.00）。
// 纵向（上/下）不放：符干、符尾、连音弧都长在上下两侧。
inline constexpr double kSolidRescueRingHorizontalWhiteMin = 0.70;
inline constexpr double kHollowLargeRescueCentroidOffsetMax = 1.3;
// 视频全音符环：带连音弧/低清时 raw NCC 可落到 0.52–0.55，WZNCC 也低，但几何仍是
// 干净的大椭圆环。仅对 HollowLarge 增加一条几何兜底：覆盖率、洞比例、实测宽高比、
// 洞圆度与相对洞心偏移同时满足才收，避免把梁间白隙/休止钩当全音符。
inline constexpr double kWholeNoteGeometryMinCoverage = 0.82;
inline constexpr double kWholeNoteGeometryMinHoleRatio = 0.18;
inline constexpr double kWholeNoteGeometryMinCircularity = 0.65;
inline constexpr double kWholeNoteGeometryMaxCentroidFraction = 0.10;

// 模板命中点（复核前的候选；字段顺序/类型与旧实现一致，输出只经由 RawNoteHead）。
struct Hit {
    float cx{0};
    float cy{0};
    float score{0}; // 验收分：实心=NCC，空心=coverage
    float ncc{0};   // 模板原始 NCC（两族同一量纲，用于候选排序/去重）
    float angle_deg{0};
    float template_width{0}; // 命中模板全轴长（deg）
    float template_height{0};
    bool hollow{false};
    bool rescued{false};
    int width{0};
    int height{0};
    float weighted_ncc{0};
    std::vector<DecisionTrace> traces; // B6：该候选的 rescue/override 评估（只观测）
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
// checks 保留全部具名 rescue 规则行；后置 gate 由同一次观察求值并进入 Decision。
enum class HeadRule : std::size_t {
    kFamilyNcc = 0,        // 族硬门：raw NCC
    kSolidInterior,        // rescue：实心内部实心墨
    kSolidOffStaff,        // rescue：谱线外弱模板
    kHollowGate,           // rescue：空心几何入口
    kHollowCoverageNarrow, // rescue：空心覆盖率窄带
    kWholeNoteGeometry,    // rescue：HollowLarge 几何兜底
    kCount,
};

// Observation/Candidate：候选只描述观察（测到的量），不带接受/拒绝结论。
struct HeadObservation {
    TemplateGroup group{TemplateGroup::kSolid};
    bool hollow_family{false};
    double raw_ncc{0.0};
    double weighted_ncc{0.0};
    double interior_ink{0.0}; // 实心族：模板椭圆内实心墨占比
    bool off_staff_position{false};
    double coverage{0.0};       // 空心族：填洞覆盖率
    double hole_ratio{0.0};     // 空心族：洞面积 / 模板椭圆面积
    HollowHoleStats hole_stats; // 空心族：最大洞形状
    int measured_width{0};
    int measured_height{0};
    double measured_cx{0.0};
    double measured_cy{0.0};
    bool solid_shape_ok{true};    // 实心凸包实心度门（solid_enough）
    bool ring_position_ok{true};  // 中心不在临时记号豁免区
    double ring_white_ratio{1.0}; // 外圈白比例；尺寸过小/样本不足时按门豁免记 1.0
    double ring_side_min{1.0};    // 左右两侧白比例较小值（实心救援横向白门）
};

// 一行具名检查：rule_id/score/threshold/passed/reason + 是否写 B6 trace（保留规则）。
struct RuleCheck {
    const char* rule_id{""};
    const char* rule{""};
    const char* evidence{""};
    const char* rescue_kind{""};
    double score{0.0};
    double threshold{0.0};
    bool passed{false};
    bool trace{false};
    const char* reason{""};
};

// Decision：全部检查行汇总后的最终结论（accept / rescue / reject + rule_id/reason）。
struct HeadDecision {
    std::array<RuleCheck, static_cast<std::size_t>(HeadRule::kCount)> checks;
    bool accepted{false};
    bool rescued{false};
    bool hollow{false};
    const char* rule_id{""};
    const char* reason{""};
};

// rescue 门（决策表与观察阶段共用同一份谓词，不保留第二份判定逻辑）。
struct HeadRescueState {
    bool raw_pass{false};
    bool solid_interior{false};
    bool solid_offstaff{false};
    bool hollow_gate{false};
    bool solid_rescue{false};
    bool hollow_rescue{false};
};

HeadRescueState head_rescue_state(const HeadObservation& observation);

// B1：对一份观察执行完整决策表（不短路），返回全部检查行与最终 Decision。
HeadDecision evaluate_head(const HeadObservation& observation,
                           const StaffSymbolOptions::NoteHeads& options);

// 保留规则的 trace 行（accepted=false，由 staff.symbols 按最终存活回填）。
DecisionTrace head_trace(const RuleCheck& check, std::string_view target, int cell,
                         const common::Rect& box);

// staff.symbols 的网格容差与 off-staff override（head.override.offstaff_tolerance）。
struct PlacementDecision {
    double tolerance_deg{0.0};
    bool accepted{false};
    bool override_passed{false};
    const char* rule_id{""};
    const char* reason{""};
    RuleCheck override_check;
};

PlacementDecision evaluate_head_placement(double distance_deg, int grid_step, double gap_deg,
                                          double weighted_ncc,
                                          const StaffSymbolOptions::NoteHeads& options);

// 候选附近 ±2px 局部对齐后取最大 WZNCC（分数公式见 ../wzncc.hpp 的共享核心）。
double weighted_zncc_best(const cv::Mat& ink, const cv::Mat& templ_image, const cv::Mat& weight,
                          const cv::Mat& line_mask, const cv::Rect& patch_rect, double line_weight);

// 模板椭圆内部实心墨占比（旧救援回退与离谱线救援共用）。
double solid_interior_ink_ratio(const cv::Mat& binary, const cv::Rect& patch_rect,
                                const HeadTemplate& templ, double deg);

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
bool verify_candidate(const CandidateContext& context, const HeadTemplate& head_template,
                      const cv::Rect& patch_rect, float score, Hit* hit);

// 模板族 → 目标类别名（notehead.filled / notehead.hollow_small / notehead.hollow_large）。
std::string_view target_name(TemplateGroup group);

// 空心候选的补洞/覆盖率/实际头尺寸测量（对所有空心候选测量，统计口径仍在调用方保持）。
void measure_hollow_geometry(const CandidateContext& context, const HeadTemplate& head_template,
                             const cv::Rect& patch_rect, HeadObservation& observation);

} // namespace aiaomr::measure::detail::headscan
