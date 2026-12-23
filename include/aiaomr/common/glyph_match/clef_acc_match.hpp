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

// binary F1：候选框在 binary 全图内（x,y,w,h）；每个候选 kind 的全部原型重采样到
// (w,h) 后 score_binary_at，同类取 max，跨 kind 取 top/second。框越界/空候选 → kind=-1。
ClefAccBankMatch match_binary_bank_at(BinaryImageView binary,
                                      std::span<const ClefAccKind> candidates, int x, int y, int w,
                                      int h);

// soft：ink 为全图 [0,1] 墨浓度；取 (x,y,w,h) ROI，每个原型重采样到 (w,h)，做**均匀权重**
// 的加权 ZNCC（等价 T01 验证的 soft NCC；需要自定义权重时直接调 weighted_zncc 做 A/B）。
ClefAccBankMatch match_soft_bank_at(FloatImageView ink, std::span<const ClefAccKind> candidates,
                                    int x, int y, int w, int h);

} // namespace aiaomr::common::glyph_match
