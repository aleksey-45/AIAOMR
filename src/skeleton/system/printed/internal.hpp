#pragma once

// S4 印刷号/多小节休止计数内部共享（非 public）：跨 TU 的单字判据与 token 产出。
// 实现按职责拆成多个 TU：
//   number_match.cpp    数字模板匹配 + 视频粗体 4→1 纠正；
//   number_tokens.cpp   号行搜索带、候选字形过滤/合并、局部阈值、粘连拆字、token 读数；
//   count_templates.cpp 计数大字软模板字库 + 孔洞判据 + 单字读数；
//   count_bar.cpp       多小节休止粗条判据（含谱线光栅厚度实测）；
//   number.cpp  印刷号读取入口（锚定/首格弱锚定）与尺度参数；
//   count.cpp   多小节休止计数入口。
// 不跨层暴露；只允许 src/skeleton/system/printed* 使用。

#include <array>
#include <optional>
#include <string_view>
#include <vector>

#include "chain.hpp"

namespace aiaomr::skeleton::detail::printed {

// 十进制 token → int；空/非数字/超出 int 范围返回 nullopt（不让 from_chars 之外抛异常）。
std::optional<int> parse_decimal(std::string_view digits);

// 数字模板匹配：allowed 过滤候选数字，accept/margin 为接受分与首名-次名分差门。
DigitMatch match_digit(const Canvas& normalized, const std::array<bool, 10>& allowed, double accept,
                       double margin);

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

// 计数大字单字读数（软模板/旧模板 + 孔洞先验）。
DigitMatch match_count_glyph(const Glyph& glyph,
                             const SkeletonThresholds& thresholds);

} // namespace aiaomr::skeleton::detail::printed
