#pragma once

// 拍号数字（timeSig0–9）产品空间 BLSME 模板库：16x24 归一化画布，每数字 K=2 个 mean 原型。
// 每个数字切片的候选 0 = proposal（只对 10 个 proposal 打分选最佳数字），候选 1..K-1 是
// verifier-only；只验证 proposal 最佳数字的 K 个候选，verify 分 >= beat_type_digit_accept
// 才接受（P0 证据：K=2、0.87；见 docs/reports 拍号数字重构记录）。无旧拍号模板 fallback。
// 数据由 tools/font_timesig_product_bank.py 生成，见 timesig_digit_template_data.inc。

#include <array>
#include <optional>
#include <utility>

#include "aiaomr/skeleton/api.hpp"
#include "common.hpp"

namespace aiaomr::skeleton::detail {

// 数据形状常量（非阈值；用 const int 避免进入 C4 constexpr 候选）。
inline const int kTimesigDigitKinds = 10;
inline const int kTimesigPrototypeCount = 20;
inline const int kTimesigProposalCandidate = 0; // 每个数字切片的候选 0 = proposal

struct TimesigDigitBank {
    std::array<int, kTimesigDigitKinds> begin{};                  // 数字 d 的候选切片起点
    std::array<int, kTimesigDigitKinds> count{};                  // 数字 d 的候选数 K（P0: 全 2）
    std::array<GlyphCanvas, kTimesigPrototypeCount> candidates{}; // 16x24 产品空间 mean 原型
    std::array<double, kTimesigPrototypeCount> norms{};           // L2 范数（解码后预计算）
};

const TimesigDigitBank& timesig_digit_bank();

// 返回 (digit, verify_score)；digit 只在 verify_score >= thresholds.marks.beat_type_digit_accept
// 时给出。proposal 阶段只对 10 个候选 0 打分（严格 >，同分取小数字）；verify 阶段取该数字
// K 个候选的 max 余弦分。空画布/零范数返回 {nullopt, 0.0}，不会产生 NaN。
std::pair<std::optional<int>, double>
match_timesig_canvas(const GlyphCanvas& canvas, const SkeletonThresholds& thresholds = {});

} // namespace aiaomr::skeleton::detail
