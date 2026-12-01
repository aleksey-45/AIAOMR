#pragma once

// S4 印刷号链/多小节休止计数的内部辅助：模板访问、共享字形判据与诊断证据。
// 产品入口 detect_printed_chain 声明在 internal.hpp；本头只放本模块内部共享的只读辅助。
// 实现按职责拆成多个 TU：
//   printed_glyph.cpp       16x24 字形归一化、数字模板、连通域等共享判据；
//   printed_number.cpp      印刷小节号读取（单/多位数字合并、小节线/首格锚定）；
//   printed_count.cpp       多小节休止计数字形（含 V 视频尺度）；
//   printed_chain_check.cpp 号链校验（严格递增/孤立跳变回退/号差对账/warning）；
//   printed_chain.cpp       单系统编排 + public 入口。
// 共用辅助放在 detail::printed 命名空间，避免与 marks/meta 的同名辅助冲突。

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>

#include "../internal.hpp"

namespace aiaomr::skeleton::detail {

// S4 诊断证据：单个候选字形的页面坐标与读数；只给 dump/标定/人工复核用。
struct PrintedGlyphEvidence {
    common::Rect rect;
    int digit{-1};                // 模板读数；-1=未读
    float score{0.0f};            // 最高模板余弦分
    float gap_deg{0.0f};          // 底边到五线谱最上线的距离（deg）
    bool count_candidate{false};  // true=多小节休止计数大字，false=印刷小节号
    bool accepted{false};         // 是否被采纳进 BoxPrinted
};

// 只读单系统局部证据；与 detect_printed_chain 同一套判据，供诊断导出。
std::vector<PrintedGlyphEvidence> printed_glyph_evidence(
    const Gray& gray, const SystemCore& system,
    const std::vector<common::Rect>& boxes, double cut, bool video_scale = false,
    const SkeletonThresholds& thresholds = {});

// ---- 本模块多个 TU 共用的判据、模板与中间结果（detail::printed 内部使用）----

namespace printed {

// 16x24 归一化画布：等比 letterbox 到 16x24 后高斯模糊，与旧 v0 tab/glyphs.py::normalize 一致。
constexpr int kCanvasWidth = 16;
constexpr int kCanvasHeight = 24;
constexpr int kCanvasPixels = kCanvasWidth * kCanvasHeight;
using Canvas = std::array<float, kCanvasPixels>;

// 印刷号判据的尺度参数；video_scale=true 时取 thresholds.printed.video_* 一组（V 类视频截图）。
struct NumberScale {
    double band_min_gap_deg{0.0};
    double band_max_gap_deg{0.0};
    double glyph_min_h_deg{0.0};
    double glyph_max_h_deg{0.0};
    double digit_accept{0.0};
    double merge_gap_deg{0.0};
    double merge_dy_deg{0.0};
    double merge_dh_ratio{0.0};
    double anchor_tol_deg{0.0};
    // V 浅灰/粘连号补救（见 SkeletonThresholds::Printed 的 video_* 注释）；默认全关。
    bool relaxed_number_cut{false};
    double local_cut_offset{0.0};
    double local_cut_max_raise{0.0};
    double local_cut_min{0.0};
    double local_cut_max{0.0};
    bool split_merged_digits{false};
    double merged_digit_min_aspect{0.0};
    double merged_digit_max_aspect{0.0};
    double merged_digit_window_min_ratio{0.0};
    double merged_digit_window_max_ratio{0.0};
    double merged_digit_valley_ratio{0.0};
    int merged_digit_max_digits{0};
    double recovered_digit_margin{0.0};
    double recovered_center_gap_deg{0.0};
};

// 旧 16x24 数字模板的 3 个粗细变体（原二值/膨胀 1/膨胀 2）与预算范数。
struct DigitTemplate {
    std::array<float, kCanvasPixels> raw{};
    std::array<float, kCanvasPixels> dilate1{};
    std::array<float, kCanvasPixels> dilate2{};
    float norm_raw{0.0f};
    float norm_dilate1{0.0f};
    float norm_dilate2{0.0f};
};

struct DigitSet {
    std::array<DigitTemplate, 10> digits{};
};

struct DigitMatch {
    int digit{-1};
    float score{0.0f};
    float runner_up{0.0f};
    bool accepted{false};
};

// 墨迹连通域字形：mask 是二值（0/255），gray 是同 rect 的原始灰度（计数软模板用）。
struct Glyph {
    common::Rect rect;  // 页面坐标
    cv::Mat mask;       // CV_8U，0/255（二值）
    cv::Mat gray;       // CV_8U，同 rect 的原始灰度（计数软模板用）
};

// 印刷号候选 token：若干紧邻字形（单/多位数字）及读数。
struct Token {
    std::vector<Glyph> glyphs;
    double center_x{0.0};
    double gap_deg{0.0};
    bool size_ok{false};
    std::vector<int> digits;  // -1=未读
    double min_score{0.0};
    // 逐字“首名模板分 − 次名模板分”的最小值；判定不可读时为 0。用于浅灰号补救的
    // 防误读闸：只有分差足够明显的候选才允许补进页级 cut 没有 token 的位置。
    double min_margin{0.0};
    int value{0};  // 0=不可读
};

// 多小节休止计数的候选字形读数。
struct CountReading {
    int count{0};
    float score{0.0f};
    bool shape_seen{false};
    std::vector<common::Rect> candidate_rects;
};

NumberScale number_scale(bool video_scale, const SkeletonThresholds& thresholds);
float l2_norm(const Canvas& values);
const std::array<uint8_t, kCanvasPixels>& digit_bitmap(int digit);
const DigitSet& digit_templates();
Canvas decode_hex_soft(std::string_view hex);
Canvas normalize_glyph(const cv::Mat& mask);
Canvas normalize_soft(const cv::Mat& gray_patch);
float cosine(const Canvas& values, const Canvas& tmpl, float tmpl_norm);

// 在 [y0,y1) x [x0,x1) 内做墨迹 8 连通域；抹掉谱线行 ±thresholds.common.line_row_pad_px。
std::vector<Glyph> component_glyphs(const Gray& gray, double cut, int y0, int y1, int x0, int x1,
                                    const std::vector<float>& staff_lines,
                                    const SkeletonThresholds& thresholds);

std::optional<int> anchor_box(const std::vector<common::Rect>& boxes, double center_x, double deg,
                              double tol_deg);

// 印刷号读取（① 小节线锚定 + ② 首格弱锚定）；返回全部候选 token 供诊断证据复用。
std::vector<Token> read_printed_numbers(const Gray& gray, const SystemCore& system,
                                        const std::vector<common::Rect>& boxes, double cut,
                                        bool video_scale, const SkeletonThresholds& thresholds,
                                        const NumberScale& scale, PrintedChain& chain);

// 多小节休止格：五线带内有一条连续粗横条（覆盖率/连续长度/厚度三闸）。
bool has_multirest_bar(const Gray& gray, double cut, const SystemCore& system,
                       const common::Rect& box, bool video_scale,
                       const SkeletonThresholds& thresholds);
CountReading read_count_digit(const Gray& gray, double cut, const SystemCore& system,
                              const common::Rect& box, bool video_scale,
                              const SkeletonThresholds& thresholds);

// 号链校验（④ 严格递增 + 孤立跳变回退 + ④b 号差对账 + 跳变/不一致 warning）。
void validate_printed_chain(PrintedChain& chain, const std::vector<bool>& has_bar,
                            const std::vector<common::Rect>& boxes, const SystemCore& system);

}  // namespace printed

}  // namespace aiaomr::skeleton::detail
