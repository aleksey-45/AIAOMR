#pragma once

// clef / accidental 银行匹配（T02，2026-12-23）：在 T01 的 9 个 BLSME 原型上做
// "每类全原型取 max → top kind / second / margin" 的候选级评分辅助。
// 只评分，不含阈值；T20（clef: treble/bass）、T21/T22（acc: sharp/flat/natural）自行选门。
// T01 证据（build/tmp/font_study/clef_acc_validation）：clef 的 soft NCC 在 mild/moderate/stress
// 上 margin 与负类上界都优于 binary F1；acc/key 用 binary F1。两种评分都提供，供 A/B。

#include <array>
#include <cstdint>
#include <span>

#include "aiaomr/common/glyph_match/glyph_match.hpp"
#include "aiaomr/common/glyph_templates/clef_acc_templates.hpp"

namespace aiaomr::common::glyph_match {

using glyph_templates::ClefAccKind;

// 懒加载缓存 T01 的 9 个原型（treble[0,2) bass[2,4) sharp[4,5) flat[5,7) natural[7,9)）；
// 进程生命周期内稳定，只读。binary 由解码 alpha>=0.5 得到；soft 为 kSoftNibble 解码 alpha。
std::span<const BinaryTemplate> clef_acc_binary_prototypes();
std::span<const SoftTemplate> clef_acc_soft_prototypes();
// 按物理 width_deg/height_deg × deg 均匀缩放的原型缓存（长宽比锁定，按 deg 缓存）。
std::span<const BinaryTemplate> clef_acc_binary_prototypes_for_deg(double deg);
std::span<const SoftTemplate> clef_acc_soft_prototypes_for_deg(double deg);

// 候选组：T20 用 clef；T21/T22 用 accidental。
inline constexpr std::array<ClefAccKind, 2> kClefCandidateKinds = {ClefAccKind::kTrebleClef,
                                                                   ClefAccKind::kBassClef};
inline constexpr std::array<ClefAccKind, 3> kAccidentalCandidateKinds = {
    ClefAccKind::kSharp, ClefAccKind::kFlat, ClefAccKind::kNatural};

struct ClefAccBankMatch {
    int kind{-1};      // top kind（ClefAccKind 数值）；无候选/非法框为 -1
    int prototype{-1}; // 胜出原型在 clef_acc_prototypes() 的全局下标；无候选为 -1
    double score{0.0}; // top 类全原型 max 分（binary F1 或 soft NCC）
    double second_score{0.0};
    double margin{0.0};                  // top - second；只给 1 个候选 kind 时 margin = score
    double coverage{0.0};                // top 原型（仅 binary；soft 为 0）
    double precision{0.0};               // top 原型（仅 binary；soft 为 0）
    std::array<double, 5> kind_scores{}; // 各 kind 最好分；非候选为 0
    std::array<int, 5> kind_prototypes{{-1, -1, -1, -1, -1}}; // 各 kind 胜出原型全局下标
};

// Legacy/测试用自由拉伸 helper：把每个候选 kind 的全部原型拉伸到 (w,h)。产品分类用
// clef_acc_binary_prototypes_for_deg + 候选尺寸门，不要用这里的自由拉伸。
ClefAccBankMatch match_binary_bank_at(BinaryImageView binary,
                                      std::span<const ClefAccKind> candidates, int x, int y, int w,
                                      int h);

// Legacy/测试用自由拉伸 helper：把原型拉伸到 ROI (w,h) 做均匀权重 ZNCC。产品 clef 用
// clef_acc_soft_prototypes_for_deg + 固定 deg 尺寸 ROI。
ClefAccBankMatch match_soft_bank_at(FloatImageView ink, std::span<const ClefAccKind> candidates,
                                    int x, int y, int w, int h);

} // namespace aiaomr::common::glyph_match
