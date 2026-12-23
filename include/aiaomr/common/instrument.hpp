#pragma once

// 乐器子类型与写谱→实音移调表（plan 20261222 §3.2）。
// common 只放值/表；sax/other/unknown 没有隐式移调（sax 必须落到具体子类型或显式量）。
// 音高口径：sounding_midi = written_midi + transpose_semitones。

#include <optional>
#include <string_view>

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
    kDrums, // 无音高；本期只能 ~ 丢弃
    kOther, // 需显式 transpose_semitones（或明确的移调覆盖）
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
    }
    return "unknown";
}

inline std::optional<Instrument> parse_instrument(std::string_view name) {
    if (name == "unknown")
        return Instrument::kUnknown;
    if (name == "bass")
        return Instrument::kBass;
    if (name == "guitar")
        return Instrument::kGuitar;
    if (name == "vocal")
        return Instrument::kVocal;
    if (name == "keys")
        return Instrument::kKeys;
    if (name == "piano")
        return Instrument::kPiano;
    if (name == "trombone")
        return Instrument::kTrombone;
    if (name == "trumpet")
        return Instrument::kTrumpet;
    if (name == "soprano_sax")
        return Instrument::kSopranoSax;
    if (name == "alto_sax")
        return Instrument::kAltoSax;
    if (name == "tenor_sax")
        return Instrument::kTenorSax;
    if (name == "baritone_sax")
        return Instrument::kBaritoneSax;
    if (name == "sax")
        return Instrument::kSax;
    if (name == "drums")
        return Instrument::kDrums;
    if (name == "other")
        return Instrument::kOther;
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
        return true;
    }
    return false;
}

// 显式覆盖优先；否则查表。是否允许该乐器（有音高/unknown 禁止）由调用方判。
inline std::optional<int> resolve_transpose_semitones(Instrument instrument,
                                                      std::optional<int> explicit_semitones) {
    if (explicit_semitones.has_value())
        return explicit_semitones;
    return default_transpose_semitones(instrument);
}

} // namespace aiaomr::common
