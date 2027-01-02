#pragma once

// S4 印刷号链/多小节休止计数的内部辅助：连通域字形、token/尺度结构、多小节粗条判据与号链校验声明。
// 产品入口 detect_printed_chain 声明在 internal/printed.hpp；本头放本模块内部共享的辅助与号行 token
// 声明。 单字数字识别（归一化、模板、匹配、TAB 分类器）已收拢到 common/glyph_match（2027-01-01）。
// 实现按职责拆分：
//   number_tokens.cpp 号行搜索带、候选过滤/合并、局部阈值、token 读数；
//   glyph_split.cpp  粘连两位数字的候选拆分；
//   glyph_window.cpp 候选窗口连通域与截断字形恢复；
//   count_bar.cpp    多小节休止粗条判据；
//   chain.cpp        印刷号读取/计数/号链校验与单系统编排 + public 入口。
// 共用辅助放在 detail::printed 命名空间，避免与 marks/meta 的同名辅助冲突。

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
    common::Rect rect; // 页面坐标
    cv::Mat mask;      // CV_8U，0/255（二值）
    cv::Mat gray;      // CV_8U，同 rect 的原始灰度（计数软模板用）
};

// 印刷号候选 token：若干紧邻字形（单/多位数字）及读数。
struct Token {
    std::vector<Glyph> glyphs;
    double center_x{0.0};
    double gap_deg{0.0};
    bool size_ok{false};
    std::vector<int> digits; // -1=未读
    double min_score{0.0};
    // 逐字“首名模板分 − 次名模板分”的最小值；判定不可读时为 0。用于浅灰号补救的
    // 防误读闸：只有分差足够明显的候选才允许补进页级 cut 没有 token 的位置。
    double min_margin{0.0};
    int value{0}; // 0=不可读
};

NumberScale number_scale(const SkeletonThresholds& thresholds);

// 在 [y0,y1) x [x0,x1) 内做墨迹 8 连通域；按实际墨迹上下沿抹掉谱线行。
std::vector<Glyph> component_glyphs(const Gray& gray, double cut, int y0, int y1, int x0, int x1,
                                    const std::vector<float>& staff_lines);

// 多小节休止格：五线带内有一条连续粗横条（覆盖率/连续长度/厚度三闸）。
bool has_multirest_bar(const Gray& gray, double cut, const SystemCore& system,
                       const common::Rect& box, const SkeletonThresholds& thresholds,
                       int content_left = 0);

// 号链校验（④ 严格递增 + 孤立跳变回退 + ④b 号差对账 + 跳变/不一致 warning）。
void validate_printed_chain(PrintedChain& chain, const std::vector<uint8_t>& has_bar,
                            const std::vector<common::Rect>& boxes, const SystemCore& system);

// --- 号行 token 拆分与读取（原 printed/internal.hpp） ---

// 十进制 token → int；空/非数字/超出 int 范围返回 nullopt（不让 from_chars 之外抛异常）。
std::optional<int> parse_decimal(std::string_view digits);

// 粘连两位数字的候选拆分（列墨谷/模板得分）；只做候选生成，不拆返回空。
std::vector<Glyph> split_touching_digits(const Glyph& glyph, double deg, double min_height_deg,
                                         double max_height_deg);

// 号行 token：搜索带内候选字形过滤/合并 + 逐字模板读数。
// split_wide 仅训练候选导出打开（把大号粘连数字拆成单字候选）；生产读数路径传 false。
std::vector<Token> number_tokens(const Gray& gray, double cut, const SystemCore& system,
                                 const std::vector<common::Rect>& boxes,
                                 const SkeletonThresholds& thresholds, bool split_wide = false);

// 浅灰号兜底：整行用页级阈值一个号都读不出时调用。号带内几乎全是纸，用带内背景
// p90-16 作局部阈值（只允许比页级 cut 抬高，上限 240），几何/模板门槛不变。
std::vector<Token> number_tokens_light(const Gray& gray, double cut, const SystemCore& system,
                                       const std::vector<common::Rect>& boxes,
                                       const SkeletonThresholds& thresholds);

} // namespace printed

} // namespace aiaomr::skeleton::detail
