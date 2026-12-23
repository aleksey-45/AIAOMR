#include "staff_pitch.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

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

// 符头在谱表上的字母+八度（写谱音高，不含调号/临时记号）。
struct StaffPosition {
    int letter{0};
    int octave{4};
};
// 谱表最下线（第 5 线）的写谱音高：贝斯 G2。当前只支持低音谱号，其它按未知处理。
std::optional<ClefBase> clef_base(skeleton::Clef clef) {
    switch (clef) {
    case skeleton::Clef::kBass:
        return ClefBase{4, 2};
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

int floor_div(int value, int divisor) {
    const int quotient = value / divisor;
    return (value % divisor != 0 && ((value < 0) != (divisor < 0))) ? quotient - 1 : quotient;
}

// 符头线/间位置 → 字母+八度；与 staff_grid 一致：line_index 0..4 为五线（0 最上），
// 超出即加线；space_index 0..3 为线间（0 最上），超出即谱表外。
StaffPosition staff_position(const measure::NoteHead& head) {
    int step = 0;
    if (head.position == measure::NoteHeadPosition::kOnLine) {
        step = (4 - head.line_index) * 2;
    } else {
        step = (4 - head.space_index) * 2 - 1;
    }
    const int absolute = 4 + step; // 最下线是 G（letter=4, octave=2）
    const int letter = ((absolute % 7) + 7) % 7;
    const int octave = 2 + floor_div(absolute, 7);
    return StaffPosition{letter, octave};
}

int accidental_offset(measure::AccidentalKind kind) {
    switch (kind) {
    case measure::AccidentalKind::kSharp:
        return 1;
    case measure::AccidentalKind::kFlat:
        return -1;
    case measure::AccidentalKind::kNatural:
        return 0;
    }
    return 0;
}

std::optional<int> attached_offset(const measure::StaffSymbols& symbols, int head_index) {
    for (const measure::Accidental& accidental : symbols.accidentals) {
        if (accidental.notehead_index == head_index) {
            return accidental_offset(accidental.kind);
        }
    }
    return std::nullopt;
}

// 显式临时记号（♯/♭/♮）覆盖调号；没有则 nullopt（沿用调号）。
// 记谱规则：临时记号对本小节后续同字母、同八度的音继续生效（如 A♯ 后同小节再出现的 A
// 仍是 A♯，原谱通常不再重画 ♯）；后出现显式还原号/变音号时由后者覆盖。
std::optional<int> explicit_offset(const measure::StaffSymbols& symbols, int head_index,
                                   const StaffPosition& position) {
    if (const auto own = attached_offset(symbols, head_index); own.has_value()) {
        return own;
    }
    for (int previous = head_index - 1; previous >= 0; --previous) {
        const measure::NoteHead& earlier = symbols.noteheads[static_cast<std::size_t>(previous)];
        const StaffPosition earlier_position = staff_position(earlier);
        if (earlier_position.letter != position.letter ||
            earlier_position.octave != position.octave) {
            continue;
        }
        if (const auto offset = attached_offset(symbols, previous); offset.has_value()) {
            return offset;
        }
    }
    return std::nullopt;
}

struct ChordAssignment {
    int max_fret{0};
    int span{0};
    int sum_fret{0};
    std::vector<int> strings; // 按输入音高顺序的弦号
    std::vector<int> frets;   // 按输入音高顺序的品
};

bool assignment_less(const ChordAssignment& left, const ChordAssignment& right) {
    if (left.max_fret != right.max_fret) {
        return left.max_fret < right.max_fret;
    }
    if (left.sum_fret != right.sum_fret) {
        return left.sum_fret < right.sum_fret;
    }
    if (left.span != right.span) {
        return left.span < right.span;
    }
    return left.strings < right.strings;
}

struct FretOption {
    int string{1};
    int fret{0};
};

} // namespace

std::optional<int> staff_head_pitch(int head_index, const measure::StaffSymbols& symbols,
                                    const PitchContext& context) {
    if (head_index < 0 || static_cast<std::size_t>(head_index) >= symbols.noteheads.size()) {
        return std::nullopt;
    }
    const auto base = clef_base(context.clef);
    if (!base.has_value()) {
        return std::nullopt;
    }
    const measure::NoteHead& head = symbols.noteheads[static_cast<std::size_t>(head_index)];
    const StaffPosition position = staff_position(head);
    const int accidental = explicit_offset(symbols, head_index, position)
                               .value_or(key_offset(position.letter, context.key_fifths));
    const int written = (position.octave + 1) * 12 +
                        kLetterSemitones[static_cast<std::size_t>(position.letter)] + accidental;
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

std::optional<std::vector<std::pair<int, int>>>
locate_chord_frets(const std::vector<int>& sounding_midis, const std::vector<int>& tuning,
                   int fret_count, const std::vector<int>& blocked_strings) {
    if (sounding_midis.empty()) {
        return std::vector<std::pair<int, int>>{};
    }
    if (tuning.empty() || fret_count < 0 || sounding_midis.size() > tuning.size()) {
        return std::nullopt;
    }
    std::vector<uint8_t> blocked(tuning.size(), 0);
    for (const int string : blocked_strings) {
        if (string >= 1 && static_cast<std::size_t>(string) <= tuning.size()) {
            blocked[static_cast<std::size_t>(string) - 1] = 1;
        }
    }
    const std::size_t count = sounding_midis.size();
    // 每个音各自列出可用的 (弦, 品)，按品升序、同品低音弦在前。
    std::vector<std::vector<FretOption>> options(count);
    for (std::size_t note = 0; note < count; ++note) {
        if (sounding_midis[note] < 0) {
            return std::nullopt;
        }
        for (std::size_t index = 0; index < tuning.size(); ++index) {
            if (blocked[index] != 0) {
                continue;
            }
            const int fret = sounding_midis[note] - tuning[index];
            if (fret < 0 || fret > fret_count) {
                continue;
            }
            options[note].push_back(FretOption{static_cast<int>(index) + 1, fret});
        }
        if (options[note].empty()) {
            return std::nullopt;
        }
        std::sort(options[note].begin(), options[note].end(),
                  [](const FretOption& left, const FretOption& right) {
                      if (left.fret != right.fret) {
                          return left.fret < right.fret;
                      }
                      return left.string < right.string;
                  });
    }
    // 分支少的音先分配，剪枝更早；结果按原音高顺序回填。
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&options](std::size_t left, std::size_t right) {
        return options[left].size() < options[right].size();
    });
    std::vector<uint8_t> used(tuning.size(), 0);
    std::vector<int> current_string(count, 0);
    std::vector<int> current_fret(count, 0);
    std::optional<ChordAssignment> best;
    const auto consider = [&](int max_fret, int min_fret, int sum_fret) {
        ChordAssignment candidate;
        candidate.max_fret = max_fret;
        candidate.span = max_fret - min_fret;
        candidate.sum_fret = sum_fret;
        candidate.strings = current_string;
        candidate.frets = current_fret;
        if (!best.has_value() || assignment_less(candidate, *best)) {
            best = std::move(candidate);
        }
    };
    // 按 order 填音；同一把位内枚举所有弦分配。剪枝：最高品/同最高品下的和品不超当前最优。
    const auto search = [&](auto&& self, std::size_t depth, int max_fret, int min_fret,
                            int sum_fret) -> void {
        if (depth == count) {
            consider(max_fret, min_fret, sum_fret);
            return;
        }
        const std::size_t note = order[depth];
        for (const FretOption& option : options[note]) {
            if (used[static_cast<std::size_t>(option.string) - 1] != 0) {
                continue;
            }
            const int next_max = std::max(max_fret, option.fret);
            const int next_min = std::min(min_fret, option.fret);
            const int next_sum = sum_fret + option.fret;
            if (best.has_value()) {
                if (next_max > best->max_fret) {
                    break; // 选项按品升序，后面的只会更高
                }
                if (next_max == best->max_fret && next_sum > best->sum_fret) {
                    continue;
                }
            }
            used[static_cast<std::size_t>(option.string) - 1] = 1;
            current_string[note] = option.string;
            current_fret[note] = option.fret;
            self(self, depth + 1, next_max, next_min, next_sum);
            used[static_cast<std::size_t>(option.string) - 1] = 0;
        }
    };
    search(search, 0, -1, std::numeric_limits<int>::max(), 0);
    if (!best.has_value()) {
        return std::nullopt;
    }
    std::vector<std::pair<int, int>> result;
    result.reserve(count);
    for (std::size_t note = 0; note < count; ++note) {
        result.emplace_back(best->strings[note], best->frets[note]);
    }
    return result;
}

} // namespace aiaomr::assemble::detail
