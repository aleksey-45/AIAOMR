#pragma once

// measure/staff 内部：符头模板扫描分段实现的共享类型、阈值常量与内部符号。
// 只在 head_*.cpp 间使用，只允许 src/measure/staff/ 内 include。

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
// 加权 ZNCC 复核门（校准见 docs/spec/measure_spec.md）：候选生成仍用 raw NCC 低门 0.35；
// raw 不过家族硬门时用 WZNCC 复核。低清/粘连实心符头 WZNCC 实测 0.83–0.93、全音符环
// 0.80–0.90；梁端/黑块/休止折线 <0.75。谱线行在 WZNCC 内降权到 0.25。
inline constexpr double kWzLineWeight = 0.25;
// 校准（真实裁片；实心/空心族）：粘连实心头 WZNCC 0.68–0.73；清晰扫描假候选 ≤0.67、
// 视频假候选 ≤0.58。全音符环真值 0.52–0.53，假候选 ≤0.51。阈值取分离区间中位：
// 实心 0.68、空心 0.52；更弱候选由族内相对门 + 几何比闸兜底。
inline constexpr double kSolidHeadWzMin = 0.68;
inline constexpr double kWholeNoteWzMin = 0.52;
// raw NCC 回退救援（相对门样本不足时仍保留）：实心要求 raw≥0.58 且椭圆内部实心墨≥0.85；
// 空心只救 0.40 以上的环候选，再叠几何闸。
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
inline constexpr double kHollowLargeRescueCoverageMin = 0.82;
inline constexpr double kHollowLargeRescueCircularityMin = 0.75;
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
    float raw_ncc{0};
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
    HeadScanScratch* scratch;
    HeadScanScratch& masks;
    cv::Mat& filled_buf;
    cv::Mat& white_buf;
    cv::Mat& white_inside_buf;
    cv::Mat& inside_ink_buf;
    std::vector<cv::Point>& ink_points;
    int cell{0};                                // B6 trace 的显示格 index
    std::vector<DecisionTrace>* trace{nullptr}; // B6 trace 收集器；空=不记录
};

// 候选复核的中间结果；字段默认值与旧实现里对应局部变量的初值一致。
struct CandidateEval {
    bool solid_rescue{false};
    bool hollow_rescue{false};
    bool hollow{false};
    double weighted_ncc{0.0};
    double accept_score{0.0};
    int measured_width{0};
    int measured_height{0};
    double measured_cx{0.0};
    double measured_cy{0.0};
    double coverage{0.0};
    double enclosed_area{0.0};
    double ellipse_area{1.0};
    HollowHoleStats hole_stats;
};

// 候选附近 ±2px 局部对齐后取最大 WZNCC（分数公式见 ../wzncc.hpp 的共享核心）。
double weighted_zncc_best(const cv::Mat& ink, const cv::Mat& templ_image, const cv::Mat& weight,
                          const cv::Mat& line_mask, const cv::Rect& patch_rect, double line_weight);

// 模板椭圆内部实心墨占比（旧救援回退与离谱线救援共用）。
double solid_interior_ink_ratio(const cv::Mat& binary, const cv::Rect& patch_rect,
                                const HeadTemplate& templ, double deg);

// 同模板族相对 WZNCC 门（样本不足时回退 fallback 绝对门）。
double relative_wz_min(const HeadScanScratch& scratch, TemplateGroup group, double fallback);

// 白环四侧白比例（左/右/上/下，按符头主轴旋转后分侧）；total 为该侧环内像素数。
struct RingSides {
    double white[4]{1.0, 1.0, 1.0, 1.0};
    int total[4]{0, 0, 0, 0};
};

// 符头外圈白环检查：排除谱线行与临时记号豁免区后，白像素比例 >= min_white；
// sides 非空时顺带写四侧白比例（判“横向两侧都是墨=梁”用）。
bool outer_ring_is_white(const cv::Mat& binary, const cv::Mat& line_mask, const cv::Mat* exemption,
                         double cx, double cy, double width, double height, double angle_deg,
                         double scale, double min_white, RingSides* sides = nullptr);

// 复核一个 NCC 命中点；通过时填 *hit 并返回 true（判断顺序与旧实现逐分支一致）。
bool verify_candidate(const CandidateContext& context, const HeadTemplate& head_template,
                      const cv::Rect& patch_rect, float score, Hit* hit);

// B6：追加一条 rescue/override 规则评估（只观测）；context.trace 为空时无操作。
void record_trace(const CandidateContext& context, const char* rule_id, const char* rule,
                  std::string_view target, std::string_view evidence, std::string_view rescue_kind,
                  double score, double threshold, bool passed, std::string_view reason,
                  const cv::Rect& patch_rect);

// B6：模板族 → 目标类别名（notehead.filled / notehead.hollow_small / notehead.hollow_large）。
std::string_view target_name(TemplateGroup group);

// 空心候选的补洞/覆盖率/实际头尺寸测量（只对空心族调用）。
void measure_hollow_geometry(const CandidateContext& context, const HeadTemplate& head_template,
                             const cv::Rect& patch_rect, CandidateEval& eval);

// HollowLarge 的几何兜底：仅当环的覆盖率/洞比例/宽高比/圆度同时成立。
bool whole_note_geometry_ok(const CandidateEval& eval, TemplateGroup group);

// 空心候选的覆盖率/洞比例/形状闸；通过时写 eval.accept_score / eval.hollow。
bool accept_hollow_candidate(const CandidateContext& context, const HeadTemplate& head_template,
                             const cv::Rect& patch_rect, CandidateEval& eval);

} // namespace aiaomr::measure::detail::headscan
