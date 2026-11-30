#pragma once

// S4 印刷号/多小节休止计数内部共享（非 public）：跨 TU 的单字判据与 token 产出。
// 实现按职责拆成多个 TU：
//   number_match.cpp    数字模板匹配 + 视频粗体 4→1 纠正；
//   number_tokens.cpp   号行搜索带、候选字形过滤/合并、局部阈值、粘连拆字、token 读数；
//   count_templates.cpp 计数大字软模板字库 + 孔洞判据 + 单字读数；
//   count_bar.cpp       多小节休止粗条判据（含谱线光栅厚度实测）；
//   printed_number.cpp  印刷号读取入口（锚定/首格弱锚定）与尺度参数；
//   printed_count.cpp   多小节休止计数入口。
// 不跨层暴露；只允许 src/skeleton/system/printed* 使用。

#include <array>
#include <vector>

#include "../printed_chain.hpp"

namespace aiaomr::skeleton::detail::printed {

// 数字模板匹配：allowed 过滤候选数字，accept/margin 为接受分与首名-次名分差门。
DigitMatch match_digit(const Canvas& normalized, const std::array<bool, 10>& allowed, double accept,
                       double margin);

// 视频粗体 1 的帽旗/右列竖干形态；把被旧模板读成 4 的粗体 1 改回 1（仅 video_scale）。
void fix_video_four_as_one(const cv::Mat& mask, bool video_scale, DigitMatch& match);

// 号行 token：搜索带内候选字形过滤/合并 + 逐字模板读数（含浅灰/粘连补救）。
std::vector<Token> number_tokens(const Gray& gray, double cut, const SystemCore& system,
                                 const std::vector<common::Rect>& boxes, bool video_scale,
                                 const SkeletonThresholds& thresholds);

// 计数大字单字读数（软模板/旧模板 + 孔洞先验）。
DigitMatch match_count_glyph(const Glyph& glyph, bool video_scale,
                             const SkeletonThresholds& thresholds);

} // namespace aiaomr::skeleton::detail::printed
