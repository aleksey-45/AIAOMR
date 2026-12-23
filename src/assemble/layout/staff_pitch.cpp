#include "staff_pitch.hpp"

#include <array>
#include <cmath>
#include <cstddef>

namespace aiaomr::assemble::detail {
namespace {

// C D E F G A B 的自然音半音（相对 C）。
constexpr std::array<int, 7> kLetterSemitones{0, 2, 4, 5, 7, 9, 11};
// 调号顺序：升号 F C G D A E B；降号 B E A D G C F。
constexpr std::array<int, 7> kSharpOrder{3, 0, 4, 1, 5, 2, 6};
constexpr std::array<int, 7> kFlatOrder{6, 2, 5, 1, 4, 0, 3};

struct ClefBase {
    int letter{0}; // 0=C..6=B
    int octave{4}; // 科学音高记号
};

// 谱表最下线（第 5 线）的写谱音高：低音 G2、高音 E4；其它按未知处理。
// 八度/乐器移调不进这里：写谱音高 = 谱面音高，发声音高再按 PitchContext.clef_transpose
// （guitar/bass −12，vocal/keys/piano 0 等 T18A instrument 表）换算。
std::optional<ClefBase> clef_base(skeleton::Clef clef) {
    switch (clef) {
    case skeleton::Clef::kBass:
        return ClefBase{4, 2};
    case skeleton::Clef::kTreble:
        return ClefBase{2, 4};
    case skeleton::Clef::kUnknown:
        return std::nullopt;
    }
    return std::nullopt;
}

int key_offset(int letter, int fifths) {
    if (fifths < -7 || fifths > 7) {
        return 0;
    }
    if (fifths > 0) {
        for (int index = 0; index < fifths; ++index) {
            if (kSharpOrder[static_cast<std::size_t>(index)] == letter) {
                return 1;
            }
        }
    } else {
        for (int index = 0; index < -fifths; ++index) {
            if (kFlatOrder[static_cast<std::size_t>(index)] == letter) {
                return -1;
            }
        }
    }
    return 0;
}

// 显式临时记号（♯/♭/♮）覆盖调号；没有则 nullopt（沿用调号）。
std::optional<int> explicit_offset(const measure::StaffSymbols& symbols, int head_index) {
    for (const measure::Accidental& accidental : symbols.accidentals) {
        if (accidental.notehead_index != head_index) {
            continue;
        }
        switch (accidental.kind) {
        case measure::AccidentalKind::kSharp:
            return 1;
        case measure::AccidentalKind::kFlat:
            return -1;
        case measure::AccidentalKind::kNatural:
            return 0;
        }
    }
    return std::nullopt;
}

int floor_div(int value, int divisor) {
    const int quotient = value / divisor;
    return (value % divisor != 0 && ((value < 0) != (divisor < 0))) ? quotient - 1 : quotient;
}

} // namespace

std::optional<int> staff_head_pitch(int head_index, const measure::StaffSymbols& symbols,
                                    const PitchContext& context) {
    if (head_index < 0 || static_cast<std::size_t>(head_index) >= symbols.noteheads.size()) {
        return std::nullopt;
    }
    const measure::NoteHead& head = symbols.noteheads[static_cast<std::size_t>(head_index)];
    const auto base = clef_base(context.clef);
    if (!base.has_value()) {
        return std::nullopt;
    }
    // 与 staff_grid 一致：line_index 0..4 为五线（0 最上），超出即加线；space_index 0..3
    // 为线间（0 最上），超出即谱表外。step 以最下线为 0 向上递增（2/线、1/间）。
    int step = 0;
    if (head.position == measure::NoteHeadPosition::kOnLine) {
        step = (4 - head.line_index) * 2;
    } else {
        step = (4 - head.space_index) * 2 - 1;
    }
    const int absolute = base->letter + step;
    const int letter = ((absolute % 7) + 7) % 7;
    const int octave = base->octave + floor_div(absolute, 7);
    const int accidental =
        explicit_offset(symbols, head_index).value_or(key_offset(letter, context.key_fifths));
    const int written =
        (octave + 1) * 12 + kLetterSemitones[static_cast<std::size_t>(letter)] + accidental;
    const int sounding = written + context.clef_transpose;
    if (sounding < 0 || sounding > 127) {
        return std::nullopt;
    }
    return sounding;
}

std::optional<std::pair<int, int>> locate_fret(int sounding_midi, const std::vector<int>& tuning,
                                               int fret_count) {
    if (tuning.empty() || fret_count < 0) {
        return std::nullopt;
    }
    std::optional<std::pair<int, int>> best;
    for (std::size_t index = 0; index < tuning.size(); ++index) {
        const int fret = sounding_midi - tuning[index];
        if (fret < 0 || fret > fret_count) {
            continue;
        }
        // 先选最低把位（品最小），同品再取低音弦，保证确定性。
        if (!best.has_value() || fret < best->second ||
            (fret == best->second && static_cast<int>(index) + 1 < best->first)) {
            best = std::make_pair(static_cast<int>(index) + 1, fret);
        }
    }
    return best;
}

} // namespace aiaomr::assemble::detail
