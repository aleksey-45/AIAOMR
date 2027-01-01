#pragma once

// S4 印刷号链/多小节休止计数的内部辅助：连通域字形、token/读数结构与号链编排声明。
// 产品入口 detect_printed_chain 声明在 internal/printed.hpp；本头只放本模块内部共享的只读辅助。
// 单字数字识别（归一化、模板、匹配、TAB 分类器）已收拢到 common/glyph_match（2027-01-01）。
// 实现按职责拆成多个 TU：
//   number_tokens.cpp 号行搜索带、候选过滤/合并、局部阈值、token 读数；
//   glyph_split.cpp  粘连两位数字的候选拆分；
//   number.cpp       印刷小节号读取（单/多位数字合并、小节线/首格锚定）；
//   count.cpp        多小节休止计数字形（含 V 视频尺度）；
//   chain_check.cpp  号链校验（严格递增/孤立跳变回退/号差对账/warning）；
//   chain.cpp        单系统编排 + public 入口。
// 共用辅助放在 detail::printed 命名空间，避免与 marks/meta 的同名辅助冲突。

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/skeleton/api.hpp"

#include "../../internal/image.hpp"
#include "../../internal/printed.hpp"
#include "../../internal/system_detect.hpp"

namespace aiaomr::skeleton::detail {

// ---- 本模块多个 TU 共用的判据、模板与中间结果（detail::printed 内部使用）----

namespace printed {

// 印刷号判据的尺度参数（P/V 共用）。
inline constexpr int kPrintedMaxDigits = 4;
inline constexpr int kCountMaxDigits = 2;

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

NumberScale number_scale(const SkeletonThresholds& thresholds);

// 在 [y0,y1) x [x0,x1) 内做墨迹 8 连通域；按实际墨迹上下沿抹掉谱线行。
std::vector<Glyph> component_glyphs(const Gray& gray, double cut, int y0, int y1, int x0, int x1,
                                    const std::vector<float>& staff_lines);

std::optional<int> anchor_box(const std::vector<common::Rect>& boxes, double center_x, double deg,
                              double tol_deg);

// 印刷号读取（① 小节线锚定 + ② 首格弱锚定）；返回全部候选 token 供诊断证据复用。
std::vector<Token> read_printed_numbers(const Gray& gray, const SystemCore& system,
                                        const std::vector<common::Rect>& boxes, double cut,
                                        const SkeletonThresholds& thresholds,
                                        const NumberScale& scale, PrintedChain& chain);

// 多小节休止格：五线带内有一条连续粗横条（覆盖率/连续长度/厚度三闸）。
bool has_multirest_bar(const Gray& gray, double cut, const SystemCore& system,
                       const common::Rect& box, const SkeletonThresholds& thresholds,
                       int content_left = 0);
CountReading read_count_digit(const Gray& gray, double cut, const SystemCore& system,
                              const common::Rect& box, const SkeletonThresholds& thresholds);

// 号链校验（④ 严格递增 + 孤立跳变回退 + ④b 号差对账 + 跳变/不一致 warning）。
void validate_printed_chain(PrintedChain& chain, const std::vector<uint8_t>& has_bar,
                            const std::vector<common::Rect>& boxes, const SystemCore& system);

}  // namespace printed

}  // namespace aiaomr::skeleton::detail
