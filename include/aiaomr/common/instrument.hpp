#pragma once

// 乐器子类型与写谱→实音移调表（plan 20261222 §3.2）。
// common 只放值/表；sax/other/unknown 没有隐式移调（sax 必须落到具体子类型或显式量）。
// 音高口径：sounding_midi = written_midi + transpose_semitones。
//
// 乐器范围：摇滚乐队 + 交响乐团常见乐器（打击乐除外）+ unknown/other。
// 只把 TAB/TAB 弦数/调弦/品数视为 fretted 乐器（bass/guitar）的属性；其它乐器 staff-only。

#include <optional>
#include <string_view>
#include <vector>

namespace aiaomr::common {

enum class Instrument {
    kUnknown = 0,
    kBass,
    kGuitar,
    kVocal,
    kKeys,
    kPiano,
    kTrombone,
    kTrumpet,
    kSopranoSax,
    kAltoSax,
    kTenorSax,
    kBaritoneSax,
    kSax,   // 泛称：不带子类型/显式移调量时不可作为可写轨
    kDrums, // 无音高；本期只能 ~ 丢弃；不在常见旋律乐器列表内
    kOther, // 需显式 transpose_semitones（或明确的移调覆盖）
    // 摇滚乐队/交响乐团常见键盘与电声
    kElectricPiano,
    kOrgan,
    kHarpsichord,
    // 交响乐团木管
    kFlute,
    kPiccolo,
    kOboe,
    kEnglishHorn,
    kClarinet,
    kBassClarinet,
    kBassoon,
    kContrabassoon,
    // 交响乐团铜管
    kFrenchHorn,
    kBassTrombone,
    kTuba,
    // 交响乐团弦乐
    kViolin,
    kViola,
    kCello,
    kDoubleBass,
    kHarp,
};

inline std::string_view instrument_name(Instrument instrument) {
    switch (instrument) {
    case Instrument::kUnknown:
        return "unknown";
    case Instrument::kBass:
        return "bass";
    case Instrument::kGuitar:
        return "guitar";
    case Instrument::kVocal:
        return "vocal";
    case Instrument::kKeys:
        return "keys";
    case Instrument::kPiano:
        return "piano";
    case Instrument::kTrombone:
        return "trombone";
    case Instrument::kTrumpet:
        return "trumpet";
    case Instrument::kSopranoSax:
        return "soprano_sax";
    case Instrument::kAltoSax:
        return "alto_sax";
    case Instrument::kTenorSax:
        return "tenor_sax";
    case Instrument::kBaritoneSax:
        return "baritone_sax";
    case Instrument::kSax:
        return "sax";
    case Instrument::kDrums:
        return "drums";
    case Instrument::kOther:
        return "other";
    case Instrument::kElectricPiano:
        return "electric_piano";
    case Instrument::kOrgan:
        return "organ";
    case Instrument::kHarpsichord:
        return "harpsichord";
    case Instrument::kFlute:
        return "flute";
    case Instrument::kPiccolo:
        return "piccolo";
    case Instrument::kOboe:
        return "oboe";
    case Instrument::kEnglishHorn:
        return "english_horn";
    case Instrument::kClarinet:
        return "clarinet";
    case Instrument::kBassClarinet:
        return "bass_clarinet";
    case Instrument::kBassoon:
        return "bassoon";
    case Instrument::kContrabassoon:
        return "contrabassoon";
    case Instrument::kFrenchHorn:
        return "french_horn";
    case Instrument::kBassTrombone:
        return "bass_trombone";
    case Instrument::kTuba:
        return "tuba";
    case Instrument::kViolin:
        return "violin";
    case Instrument::kViola:
        return "viola";
    case Instrument::kCello:
        return "cello";
    case Instrument::kDoubleBass:
        return "double_bass";
    case Instrument::kHarp:
        return "harp";
    }
    return "unknown";
}

inline std::optional<Instrument> parse_instrument(std::string_view name) {
    // 规范名与常见别名；大小写仍按既有 CLI 口径要求小写。
    if (name == "unknown")
        return Instrument::kUnknown;
    if (name == "bass" || name == "bass_guitar" || name == "electric_bass")
        return Instrument::kBass;
    if (name == "guitar" || name == "acoustic_guitar" || name == "electric_guitar")
        return Instrument::kGuitar;
    if (name == "vocal" || name == "vocals" || name == "voice" || name == "lead_vocal")
        return Instrument::kVocal;
    if (name == "keys" || name == "synth" || name == "synthesizer" || name == "keyboard")
        return Instrument::kKeys;
    if (name == "piano" || name == "grand_piano" || name == "acoustic_piano")
        return Instrument::kPiano;
    if (name == "trombone")
        return Instrument::kTrombone;
    if (name == "trumpet")
        return Instrument::kTrumpet;
    if (name == "soprano_sax" || name == "soprano_saxophone")
        return Instrument::kSopranoSax;
    if (name == "alto_sax" || name == "alto_saxophone")
        return Instrument::kAltoSax;
    if (name == "tenor_sax" || name == "tenor_saxophone")
        return Instrument::kTenorSax;
    if (name == "baritone_sax" || name == "baritone_saxophone")
        return Instrument::kBaritoneSax;
    if (name == "sax")
        return Instrument::kSax;
    if (name == "drums" || name == "drum_kit" || name == "percussion")
        return Instrument::kDrums;
    if (name == "other")
        return Instrument::kOther;
    if (name == "electric_piano" || name == "epiano" || name == "rhodes")
        return Instrument::kElectricPiano;
    if (name == "organ" || name == "pipe_organ" || name == "church_organ")
        return Instrument::kOrgan;
    if (name == "harpsichord" || name == "cembalo")
        return Instrument::kHarpsichord;
    if (name == "flute")
        return Instrument::kFlute;
    if (name == "piccolo")
        return Instrument::kPiccolo;
    if (name == "oboe")
        return Instrument::kOboe;
    if (name == "english_horn" || name == "cor_anglais")
        return Instrument::kEnglishHorn;
    if (name == "clarinet")
        return Instrument::kClarinet;
    if (name == "bass_clarinet")
        return Instrument::kBassClarinet;
    if (name == "bassoon")
        return Instrument::kBassoon;
    if (name == "contrabassoon" || name == "double_bassoon")
        return Instrument::kContrabassoon;
    if (name == "french_horn" || name == "horn")
        return Instrument::kFrenchHorn;
    if (name == "bass_trombone")
        return Instrument::kBassTrombone;
    if (name == "tuba")
        return Instrument::kTuba;
    if (name == "violin" || name == "fiddle")
        return Instrument::kViolin;
    if (name == "viola")
        return Instrument::kViola;
    if (name == "cello" || name == "violoncello")
        return Instrument::kCello;
    if (name == "double_bass" || name == "contrabass" || name == "upright_bass")
        return Instrument::kDoubleBass;
    if (name == "harp")
        return Instrument::kHarp;
    return std::nullopt;
}

// 仅表内乐器有隐式移调；sax/other/unknown/drums 返回 nullopt（拒绝而非默认 0）。
inline std::optional<int> default_transpose_semitones(Instrument instrument) {
    switch (instrument) {
    case Instrument::kBass:
    case Instrument::kGuitar:
        return -12;
    case Instrument::kVocal:
    case Instrument::kKeys:
    case Instrument::kPiano:
    case Instrument::kTrombone:
        return 0;
    case Instrument::kTrumpet:
    case Instrument::kSopranoSax:
        return -2;
    case Instrument::kAltoSax:
        return -9;
    case Instrument::kTenorSax:
        return -14;
    case Instrument::kBaritoneSax:
        return -21;
    case Instrument::kSax:
    case Instrument::kOther:
    case Instrument::kUnknown:
    case Instrument::kDrums:
        return std::nullopt;
    case Instrument::kElectricPiano:
    case Instrument::kOrgan:
    case Instrument::kHarpsichord:
    case Instrument::kFlute:
    case Instrument::kOboe:
    case Instrument::kBassoon:
    case Instrument::kBassTrombone:
    case Instrument::kTuba:
    case Instrument::kViolin:
    case Instrument::kViola:
    case Instrument::kCello:
    case Instrument::kHarp:
        return 0;
    case Instrument::kPiccolo:
        return 12;
    case Instrument::kEnglishHorn:
    case Instrument::kFrenchHorn:
        return -7;
    case Instrument::kClarinet:
        return -2;
    case Instrument::kBassClarinet:
        return -14;
    case Instrument::kContrabassoon:
    case Instrument::kDoubleBass:
        return -12;
    }
    return std::nullopt;
}

inline bool instrument_is_pitched(Instrument instrument) {
    switch (instrument) {
    case Instrument::kUnknown:
    case Instrument::kDrums:
        return false;
    case Instrument::kBass:
    case Instrument::kGuitar:
    case Instrument::kVocal:
    case Instrument::kKeys:
    case Instrument::kPiano:
    case Instrument::kTrombone:
    case Instrument::kTrumpet:
    case Instrument::kSopranoSax:
    case Instrument::kAltoSax:
    case Instrument::kTenorSax:
    case Instrument::kBaritoneSax:
    case Instrument::kSax:
    case Instrument::kOther:
    case Instrument::kElectricPiano:
    case Instrument::kOrgan:
    case Instrument::kHarpsichord:
    case Instrument::kFlute:
    case Instrument::kPiccolo:
    case Instrument::kOboe:
    case Instrument::kEnglishHorn:
    case Instrument::kClarinet:
    case Instrument::kBassClarinet:
    case Instrument::kBassoon:
    case Instrument::kContrabassoon:
    case Instrument::kFrenchHorn:
    case Instrument::kBassTrombone:
    case Instrument::kTuba:
    case Instrument::kViolin:
    case Instrument::kViola:
    case Instrument::kCello:
    case Instrument::kDoubleBass:
    case Instrument::kHarp:
        return true;
    }
    return false;
}

// 只有 guitar/bass 是 TAB 承载乐器：TAB 行、弦数、标准调弦、品数只对它们有意义。
inline bool instrument_has_tab(Instrument instrument) {
    return instrument == Instrument::kBass || instrument == Instrument::kGuitar;
}

// 缺省弦数：仅 fretted 乐器；bass=4、guitar=6，其它=0（不适用/未知）。
inline int default_string_count(Instrument instrument) {
    if (instrument == Instrument::kBass)
        return 4;
    if (instrument == Instrument::kGuitar)
        return 6;
    return 0;
}

// 缺省 staff 数：钢琴/电子键盘/管风琴/羽管键琴/竖琴=2，其它 pitched 乐器=1；
// unknown/无音高=0。显式 rows/轨数可以覆盖（本函数只是缺省推导，不是格式限制）。
inline int default_staves(Instrument instrument) {
    switch (instrument) {
    case Instrument::kPiano:
    case Instrument::kKeys:
    case Instrument::kElectricPiano:
    case Instrument::kOrgan:
    case Instrument::kHarpsichord:
    case Instrument::kHarp:
        return 2;
    case Instrument::kUnknown:
    case Instrument::kDrums:
        return 0;
    default:
        return instrument_is_pitched(instrument) ? 1 : 0;
    }
}

// 缺省 GP5 GM program（0 起）；nullopt 表示必须显式给 program。
inline std::optional<int> default_program(Instrument instrument) {
    switch (instrument) {
    case Instrument::kBass:
        return 33; // Electric Bass (finger)
    case Instrument::kGuitar:
        return 25; // Acoustic Guitar (steel)
    case Instrument::kVocal:
        return 53; // Voice Oohs
    case Instrument::kKeys:
        return 4; // Electric Piano 1
    case Instrument::kPiano:
        return 0; // Acoustic Grand Piano
    case Instrument::kTrombone:
        return 57;
    case Instrument::kTrumpet:
        return 56;
    case Instrument::kSopranoSax:
        return 64;
    case Instrument::kAltoSax:
        return 65;
    case Instrument::kTenorSax:
        return 66;
    case Instrument::kBaritoneSax:
        return 67;
    case Instrument::kSax:
        return 65; // 泛称回放音色缺省 Alto Sax；移调仍须显式
    case Instrument::kOther:
        return 48; // 泛称回放音色缺省 Strings；移调仍须显式
    case Instrument::kElectricPiano:
        return 4;
    case Instrument::kOrgan:
        return 19; // Church Organ
    case Instrument::kHarpsichord:
        return 6;
    case Instrument::kFlute:
        return 73;
    case Instrument::kPiccolo:
        return 72;
    case Instrument::kOboe:
        return 68;
    case Instrument::kEnglishHorn:
        return 69;
    case Instrument::kClarinet:
    case Instrument::kBassClarinet:
        return 71;
    case Instrument::kBassoon:
    case Instrument::kContrabassoon:
        return 70;
    case Instrument::kFrenchHorn:
        return 60;
    case Instrument::kBassTrombone:
        return 57;
    case Instrument::kTuba:
        return 58;
    case Instrument::kViolin:
        return 40;
    case Instrument::kViola:
        return 41;
    case Instrument::kCello:
        return 42;
    case Instrument::kDoubleBass:
        return 43;
    case Instrument::kHarp:
        return 46;
    case Instrument::kUnknown:
    case Instrument::kDrums:
        return std::nullopt;
    }
    return std::nullopt;
}

// 标准调弦（MIDI，低音弦在前）：仅 guitar/bass；其它乐器/不支持的弦数返回 nullopt。
// bass 4/5/6/7 = E1A1D2G2，加 B0、C3、F3；guitar 6/7 = E2A2D3G3B3E4，加 B1。
inline std::optional<std::vector<int>> default_tuning(Instrument instrument, int string_count) {
    if (instrument == Instrument::kBass) {
        switch (string_count) {
        case 4:
            return std::vector<int>{28, 33, 38, 43};
        case 5:
            return std::vector<int>{23, 28, 33, 38, 43};
        case 6:
            return std::vector<int>{23, 28, 33, 38, 43, 48};
        case 7:
            return std::vector<int>{23, 28, 33, 38, 43, 48, 53};
        default:
            return std::nullopt;
        }
    }
    if (instrument == Instrument::kGuitar) {
        switch (string_count) {
        case 6:
            return std::vector<int>{40, 45, 50, 55, 59, 64};
        case 7:
            return std::vector<int>{35, 40, 45, 50, 55, 59, 64};
        default:
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// 显式覆盖优先；否则查表。是否允许该乐器（有音高/unknown 禁止）由调用方判。
inline std::optional<int> resolve_transpose_semitones(Instrument instrument,
                                                      std::optional<int> explicit_semitones) {
    if (explicit_semitones.has_value())
        return explicit_semitones;
    return default_transpose_semitones(instrument);
}

} // namespace aiaomr::common
