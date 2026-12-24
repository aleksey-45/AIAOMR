#pragma once

// assemble/layout 内部：五线谱符头 → 音高 → (弦, 品)。
// staff 只给线/间位置与临时记号，谱号/调号来自 skeleton::ScoreMeta；音高换算只在本文件做。
// 只在 score_doc 内使用。

#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::assemble::detail {

struct PitchContext {
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    int key_fifths{0};
    std::vector<int> tuning; // 低音弦在前，发声音高（MIDI）
    int fret_count{24};
    int clef_transpose{-12}; // 谱面音高 → 发声音高的移调（贝斯谱默认 -12）
};

// staff 符头 → 发声音高（MIDI）；谱号未知/位置越界/调号非法时返回 nullopt，不猜。
// 谱号用 bass(G2)/treble(E4) 基音。小节内临时记号按该 staff 线/间对应的写谱字母+八度
// 延续到后续同位置符头（如 A♯ 之后的 A 仍是 A♯）；同位置显式还原号覆盖（后续保持 0），
// 再出现显式♯/♭覆盖；时间序按符头 cx 升序、同拍和弦按 cy 自上而下（再按下标），同拍各按
// 自己线位；不同八度/线间/staff 不传播；每小节独立回 key（不跨调用保留状态）。
std::optional<int> staff_head_pitch(int head_index, const measure::StaffSymbols& symbols,
                                    const PitchContext& context);

// 发声音高 → (弦号 1=最低弦, 品)；所有弦都放不下（0..fret_count）时返回 nullopt。
std::optional<std::pair<int, int>> locate_fret(int sounding_midi, const std::vector<int>& tuning,
                                               int fret_count);

// 同拍同时发声的一组音高 → 每音 (弦号, 品)；弦互不相同，blocked_strings 里的弦不可用
// （tie 延续占用）。先选最高品最小，再选和品最小、品跨度最小，最后按弦号字典序定序，
// 保证确定性；无可行分配时返回 nullopt（不猜）。单音结果与 locate_fret 一致。
std::optional<std::vector<std::pair<int, int>>>
locate_chord_frets(const std::vector<int>& sounding_midis, const std::vector<int>& tuning,
                   int fret_count, const std::vector<int>& blocked_strings);

} // namespace aiaomr::assemble::detail
