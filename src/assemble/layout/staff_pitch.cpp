#include "staff_pitch.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <utility>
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

// 谱表最下线（第 5 线）的写谱音高：低音 G2、高音 E4；其它按未知处理。
// 八度/乐器移调不进这里：写谱音高 = 谱面音高，发声音高再按 PitchContext.clef_transpose
// （guitar/bass −12，vocal/keys/piano 0 等 T18A instrument 表）换算。
// 符头在谱表上的字母+八度（写谱音高，不含调号/临时记号）。
struct StaffPosition {
    int letter{0};
    int octave{4};
};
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

int floor_div(int value, int divisor) {
    const int quotient = value / divisor;
    return (value % divisor != 0 && ((value < 0) != (divisor < 0))) ? quotient - 1 : quotient;
}

// 符头线/间位置 → 字母+八度；与 staff_symbols 的 NoteGrid 一致：line_index 0..4 为五线（0 最上），
// 超出即加线；space_index 0..3 为线间（0 最上），超出即谱表外。基音随谱号（bass G2/
// treble E4），不能固定 G2。
StaffPosition staff_position(const measure::NoteHead& head, const ClefBase& base) {
    int step = 0;
    if (head.position == measure::NoteHeadPosition::kOnLine) {
        step = (4 - head.line_index) * 2;
    } else {
        step = (4 - head.space_index) * 2 - 1;
    }
    const int absolute = base.letter + step;
    const int letter = ((absolute % 7) + 7) % 7;
    const int octave = base.octave + floor_div(absolute, 7);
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

// 显式临时记号（♯/♭/♮）覆盖调号与 carry；多个附着同一 head 时取首个（与旧口径一致）。
std::map<int, int> attached_offsets(const measure::StaffSymbols& symbols) {
    std::map<int, int> offsets;
    for (const measure::Accidental& accidental : symbols.accidentals) {
        if (accidental.notehead_index < 0 ||
            static_cast<std::size_t>(accidental.notehead_index) >= symbols.noteheads.size()) {
            continue;
        }
        offsets.try_emplace(accidental.notehead_index, accidental_offset(accidental.kind));
    }
    return offsets;
}

// 小节内临时号作用域：状态 key = 该 staff 线/间对应的写谱字母+八度（不含调号/临时号）。
// 显式号写入/覆盖状态；无显式号沿用状态，否则回 key。同小节内按真实时间序（cx 升序；
// 同拍和弦按 cy 自上而下、再按下标）处理；不同八度、不同线/间、不同 staff 状态互不影响。
// 状态不跨调用保留（每小节一次 staff_head_pitch 调用即新小节，回 key）。
std::vector<std::optional<int>> resolve_staff_pitches(const measure::StaffSymbols& symbols,
                                                      const PitchContext& context) {
    std::vector<std::optional<int>> result(symbols.noteheads.size());
    std::vector<std::size_t> order(symbols.noteheads.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&symbols](std::size_t left, std::size_t right) {
        const measure::NoteHead& a = symbols.noteheads[left];
        const measure::NoteHead& b = symbols.noteheads[right];
        if (a.cx != b.cx) {
            return a.cx < b.cx;
        }
        if (a.cy != b.cy) {
            return a.cy < b.cy;
        }
        return left < right;
    });
    const std::map<int, int> explicit_offsets = attached_offsets(symbols);
    const auto base = clef_base(context.clef);
    if (!base.has_value()) {
        return result;
    }
    std::map<std::pair<int, int>, int> carry;
    for (const std::size_t index : order) {
        const StaffPosition position = staff_position(symbols.noteheads[index], *base);
        const auto key = std::make_pair(position.letter, position.octave);
        int accidental = 0;
        const auto own = explicit_offsets.find(static_cast<int>(index));
        if (own != explicit_offsets.end()) {
            accidental = own->second;
            carry[key] = accidental;
        } else if (const auto found = carry.find(key); found != carry.end()) {
            accidental = found->second;
        } else {
            accidental = key_offset(position.letter, context.key_fifths);
        }
        const int written = (position.octave + 1) * 12 +
                            kLetterSemitones[static_cast<std::size_t>(position.letter)] +
                            accidental;
        const int sounding = written + context.clef_transpose;
        if (sounding >= 0 && sounding <= 127) {
            result[index] = sounding;
        }
    }
    return result;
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
    const std::vector<std::optional<int>> pitches = resolve_staff_pitches(symbols, context);
    return pitches[static_cast<std::size_t>(head_index)];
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
