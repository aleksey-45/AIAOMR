#pragma once

// 写谱音高与 TAB 位置值类型（plan 20261222 §3.2；T18A 归 common，T17/T19D 共用）。
// 音高方向：sounding_midi = written_midi + transpose_semitones；Pitch.midi 是写谱 MIDI。
// 拼写（step/alter/octave）由调用方给出；pitch_from_midi 提供确定性、调号感知的回推。

#include <optional>
#include <string_view>

namespace aiaomr::common {

// C D E F G A B = 0..6；自然音半音相对 C = {0,2,4,5,7,9,11}。
enum class PitchStep : int {
    kC = 0,
    kD,
    kE,
    kF,
    kG,
    kA,
    kB,
};

// 写谱音高：step/alter/octave 为记谱拼写；midi 必须等于 (octave+1)*12 + 自然音半音 + alter，
// 且在 0..127。midi 可被 validate 校验，不让拼写与数值成为两个真相。
struct Pitch {
    PitchStep step{PitchStep::kC};
    int alter{0};
    int octave{4};
    int midi{60};

    bool operator==(const Pitch&) const = default;
};

// TAB 位置：string 1 = 最低音弦（与 measure/assemble 一致）；fret 0..99。
struct TabPosition {
    int string{0};
    int fret{0};

    bool operator==(const TabPosition&) const = default;
};

inline std::string_view pitch_step_name(PitchStep step) {
    switch (step) {
    case PitchStep::kC:
        return "C";
    case PitchStep::kD:
        return "D";
    case PitchStep::kE:
        return "E";
    case PitchStep::kF:
        return "F";
    case PitchStep::kG:
        return "G";
    case PitchStep::kA:
        return "A";
    case PitchStep::kB:
        return "B";
    }
    return "";
}

inline std::optional<PitchStep> parse_pitch_step(std::string_view name) {
    for (const PitchStep step : {PitchStep::kC, PitchStep::kD, PitchStep::kE, PitchStep::kF,
                                 PitchStep::kG, PitchStep::kA, PitchStep::kB}) {
        if (pitch_step_name(step) == name) {
            return step;
        }
    }
    return std::nullopt;
}

inline int pitch_step_semitones(PitchStep step) {
    switch (step) {
    case PitchStep::kC:
        return 0;
    case PitchStep::kD:
        return 2;
    case PitchStep::kE:
        return 4;
    case PitchStep::kF:
        return 5;
    case PitchStep::kG:
        return 7;
    case PitchStep::kA:
        return 9;
    case PitchStep::kB:
        return 11;
    }
    return 0;
}

inline int pitch_midi(PitchStep step, int alter, int octave) {
    return (octave + 1) * 12 + pitch_step_semitones(step) + alter;
}

// step 合法、midi 与拼写一致、midi 在 0..127。
inline bool pitch_valid(const Pitch& pitch) {
    const int step = static_cast<int>(pitch.step);
    if (step < 0 || step > 6) {
        return false;
    }
    const int midi = pitch_midi(pitch.step, pitch.alter, pitch.octave);
    return midi == pitch.midi && midi >= 0 && midi <= 127;
}

// MIDI -> 确定性写谱拼写：优先用 key_fifths 调号内已升降的音名字母，其次自然音字母；
// 调外音按调号方向拼（升号调/无调号用升号，降号调用降号）。key_fifths 越界按 ±7 夹取。
// 返回 nullopt 当且仅当 midi 不在 0..127。
inline std::optional<Pitch> pitch_from_midi(int midi, int key_fifths) {
    if (midi < 0 || midi > 127) {
        return std::nullopt;
    }
    constexpr int kSharpOrder[7] = {3, 0, 4, 1, 5, 2, 6}; // F C G D A E B
    constexpr int kFlatOrder[7] = {6, 2, 5, 1, 4, 0, 3};  // B E A D G C F
    int key_alter[7] = {};
    const int fifths = key_fifths < -7 ? -7 : (key_fifths > 7 ? 7 : key_fifths);
    if (fifths > 0) {
        for (int index = 0; index < fifths; ++index) {
            key_alter[kSharpOrder[index]] += 1;
        }
    } else {
        for (int index = 0; index < -fifths; ++index) {
            key_alter[kFlatOrder[index]] -= 1;
        }
    }
    const int pitch_class = midi % 12;
    const auto make = [midi](int letter, int alter) -> std::optional<Pitch> {
        const PitchStep step = static_cast<PitchStep>(letter);
        const int natural = pitch_step_semitones(step);
        const int octave = (midi - natural - alter) / 12 - 1;
        Pitch pitch{step, alter, octave, midi};
        if (!pitch_valid(pitch)) {
            return std::nullopt;
        }
        return pitch;
    };
    // 1) 调号内被升降的音名字母优先（如 C# 调的 E#、Cb 调的 Fb）。
    for (int letter = 0; letter < 7; ++letter) {
        if (key_alter[letter] == 0) {
            continue;
        }
        if ((pitch_step_semitones(static_cast<PitchStep>(letter)) + key_alter[letter] + 12) % 12 ==
            pitch_class) {
            return make(letter, key_alter[letter]);
        }
    }
    // 2) 自然音字母（调号改变了该字母时，本 MIDI 可视为显式还原音，如 G 调的 F♮）。
    for (int letter = 0; letter < 7; ++letter) {
        if (pitch_step_semitones(static_cast<PitchStep>(letter)) == pitch_class) {
            return make(letter, 0);
        }
    }
    // 3) 调外音：按调号方向选临时升降。
    if (fifths < 0) {
        for (int letter = 0; letter < 7; ++letter) {
            if ((pitch_step_semitones(static_cast<PitchStep>(letter)) - 1 + 12) % 12 ==
                pitch_class) {
                return make(letter, -1);
            }
        }
    } else {
        for (int letter = 0; letter < 7; ++letter) {
            if ((pitch_step_semitones(static_cast<PitchStep>(letter)) + 1) % 12 == pitch_class) {
                return make(letter, 1);
            }
        }
    }
    return std::nullopt;
}

} // namespace aiaomr::common
