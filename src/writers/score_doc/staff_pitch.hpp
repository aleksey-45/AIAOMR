#pragma once

// writers/score_doc 内部：五线谱符头 → 音高 → (弦, 品)。
// staff 只给线/间位置与临时记号，谱号/调号来自 skeleton::ScoreMeta；音高换算只在本文件做。
// 只在 score_doc 内使用。

#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::writers::detail {

struct PitchContext {
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    int key_fifths{0};
    std::vector<int> tuning; // 低音弦在前，发声音高（MIDI）
    int fret_count{24};
    int clef_transpose{-12}; // 谱面音高 → 发声音高的移调（贝斯谱默认 -12）
};

// staff 符头 → 发声音高（MIDI）；谱号未知/位置越界/调号非法时返回 nullopt，不猜。
std::optional<int> staff_head_pitch(int head_index, const measure::StaffSymbols& symbols,
                                    const PitchContext& context);

// 发声音高 → (弦号 1=最低弦, 品)；所有弦都放不下（0..fret_count）时返回 nullopt。
std::optional<std::pair<int, int>> locate_fret(int sounding_midi,
                                               const std::vector<int>& tuning, int fret_count);

} // namespace aiaomr::writers::detail
