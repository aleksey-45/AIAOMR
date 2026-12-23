#include "project.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/instrument.hpp"

namespace aiaomr::writers::detail {
namespace {

using common::ErrorCode;

// 首 16 通道内 primary/effect 相邻成对并避开打击乐通道 9 → 7 对；跨端口分配 T05 未验证。
constexpr std::array<std::pair<int, int>, kMaxGp5Tracks> kChannelPairs = {{
    {0, 1},
    {2, 3},
    {4, 5},
    {6, 7},
    {10, 11},
    {12, 13},
    {14, 15},
}};

std::string track_prefix(const assemble::Track& track) {
    return "track '" + track.header.id + "': ";
}

std::string beat_prefix(const assemble::Track& track, int measure_number, int beat_index) {
    return track_prefix(track) + "measure " + std::to_string(measure_number) + " beat " +
           std::to_string(beat_index + 1) + ": ";
}

// assemble 的 TAB string 1 = 最低弦；GP5 的 string 1 = 最高弦。
int gp_string_for_tab(int document_string, int string_count) {
    return string_count - document_string + 1;
}

void sort_notes(std::vector<Gp5Note>& notes) {
    std::sort(notes.begin(), notes.end(),
              [](const Gp5Note& left, const Gp5Note& right) { return left.string < right.string; });
}

// slur 覆盖 [from_beat, to_beat) 的拍标 hammer/legato 位（终点不加）；范围由 assemble validate
// 保证。
std::vector<bool> hammer_flags(int beat_count, const std::vector<assemble::SlurSpan>& slurs) {
    std::vector<bool> flags(static_cast<std::size_t>(beat_count), false);
    for (const assemble::SlurSpan& slur : slurs) {
        for (int beat = slur.from_beat; beat < slur.to_beat; ++beat) {
            flags[static_cast<std::size_t>(beat)] = true;
        }
    }
    return flags;
}

struct VirtualMapping {
    int string{0};
    int fret{0};
};

// T05 网格映射：高→低第一条满足 0 <= sounding - tuning <= 36 的未占用弦（单音即 T05 规则）。
// 和弦按音高升序贪心占用弦：每音的可用弦是五度/调弦区间上的连续段，按音高升序取最高可用弦
// 等价于区间匹配的最优贪心；仍无可用弦则不可表示（GP5 同拍同弦不允许重复）。
std::optional<VirtualMapping> map_virtual_pitch(int sounding, const std::array<bool, 8>& used) {
    for (int index = 0; index < kVirtualStringCount; ++index) {
        const int fret = sounding - kVirtualTuningHighToLow[index];
        if (fret < 0 || fret > kVirtualFretCount) {
            continue;
        }
        const int gp_string = index + 1;
        if (used[static_cast<std::size_t>(gp_string)]) {
            continue;
        }
        return VirtualMapping{gp_string, fret};
    }
    return std::nullopt;
}

} // namespace

std::optional<int> resolve_program(const assemble::TrackHeader& header) {
    if (header.program.has_value()) {
        return header.program;
    }
    switch (header.instrument) {
    case common::Instrument::kBass:
        return 33; // Electric Bass (finger)：与旧单轨目标一致
    case common::Instrument::kGuitar:
        return 25; // Acoustic Guitar (steel)
    case common::Instrument::kVocal:
        return 53; // Voice Oohs（T05 probe 口径）
    case common::Instrument::kKeys:
        return 4; // Electric Piano 1
    case common::Instrument::kPiano:
        return 0; // Acoustic Grand Piano
    case common::Instrument::kTrombone:
        return 57;
    case common::Instrument::kTrumpet:
        return 56;
    case common::Instrument::kSopranoSax:
        return 64;
    case common::Instrument::kAltoSax:
        return 65;
    case common::Instrument::kTenorSax:
        return 66;
    case common::Instrument::kBaritoneSax:
        return 67;
    case common::Instrument::kSax:
        return 65; // 泛称回放音色缺省 Alto Sax；移调由 canonical 显式量决定
    case common::Instrument::kOther:
        return 48; // 泛称回放音色缺省 Strings；移调由 canonical 显式量决定
    case common::Instrument::kUnknown:
    case common::Instrument::kDrums:
        return std::nullopt;
    }
    return std::nullopt;
}

int transpose_key_fifths_shift(int semitones) {
    // 移调半音数 → 五度圈拼写（八度不改变）：-2 → -2（Bb）、-9 → -3（Eb）、-14 → -2、-21 → -3。
    static constexpr int kShiftByPitchClass[12] = {0, -5, 2, -3, 4, -1, 6, 1, -4, 3, -2, 5};
    const int pitch_class = ((semitones % 12) + 12) % 12;
    return kShiftByPitchClass[pitch_class];
}

common::Result<std::vector<const assemble::Track*>>
resolve_write_tracks(const assemble::ScoreDocument& document,
                     std::span<const common::TrackId> write_tracks) {
    std::vector<const assemble::Track*> selected;
    if (document.tracks.empty()) {
        return selected; // 旧单轨文档没有 track 容器
    }
    const auto find_track = [&document](const common::TrackId& id) -> const assemble::Track* {
        for (const assemble::Track& track : document.tracks) {
            if (track.header.id == id) {
                return &track;
            }
        }
        return nullptr;
    };
    if (write_tracks.empty()) {
        if (!document.target.has_value()) {
            return common::make_error(ErrorCode::kWriteFailed, "canonical: target 缺失");
        }
        const assemble::Track* target = find_track(document.target->track);
        if (target == nullptr) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "target track '" + document.target->track + "' 不存在");
        }
        selected.push_back(target);
        return selected;
    }
    std::set<common::TrackId> seen;
    for (const common::TrackId& id : write_tracks) {
        if (!seen.insert(id).second) {
            continue;
        }
        const assemble::Track* track = find_track(id);
        if (track == nullptr) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "write_tracks: 未知 track '" + id + "'");
        }
        selected.push_back(track);
    }
    return selected;
}

namespace {

// 旧单轨文档：tracks 为空，字段全部来自 ScoreDocument.header/measures（历史字节路径）。
Gp5Projection project_legacy(const assemble::ScoreDocument& document) {
    Gp5Projection out;
    const assemble::ScoreHeader& header = document.header;
    for (const assemble::Measure& measure : document.measures) {
        Gp5MeasureHeader mh;
        mh.time_beats = measure.time_beats;
        mh.time_beat_type = measure.time_beat_type;
        mh.key_fifths = measure.key_fifths;
        mh.key_major = measure.key_major;
        mh.barline = measure.barline;
        mh.repeat_open = measure.repeat_open;
        mh.repeat_close = measure.repeat_close;
        mh.repeat_alternative = measure.repeat_alternative;
        out.headers.push_back(mh);
    }
    Gp5Track track;
    track.id = "bass";
    track.name = "Bass";
    track.tablature = true;
    track.string_count = header.string_count;
    track.tuning = header.tuning;
    track.fret_count = header.fret_count;
    track.clef_transpose = header.clef_transpose;
    // 与旧编码器一致：最低音弦 < A#2(34) 时 secondary 记 12（PyGuitarPro 缺省规则）。
    track.clef_transpose_secondary = header.tuning.empty() || header.tuning.front() < 35 ? 12 : 0;
    track.channel = kChannelPairs[0].first;
    track.effect_channel = kChannelPairs[0].second;
    track.program = 33;
    for (const assemble::Measure& measure : document.measures) {
        Gp5TrackMeasure out_measure;
        const std::vector<bool> hammer =
            hammer_flags(static_cast<int>(measure.beats.size()), measure.slurs);
        for (std::size_t index = 0; index < measure.beats.size(); ++index) {
            const assemble::Beat& beat = measure.beats[index];
            Gp5Beat out_beat;
            out_beat.duration = beat.duration;
            out_beat.dotted = beat.dotted;
            out_beat.kind = beat.kind;
            out_beat.text = beat.text;
            out_beat.hammer = hammer[index];
            for (const assemble::Note& note : beat.notes) {
                Gp5Note out_note;
                out_note.string = gp_string_for_tab(note.string, header.string_count);
                out_note.fret = note.fret;
                out_note.kind = note.kind;
                out_note.ghost = note.ghost;
                out_note.slides = note.slides;
                out_beat.notes.push_back(std::move(out_note));
            }
            sort_notes(out_beat.notes);
            out_measure.beats.push_back(std::move(out_beat));
        }
        track.measures.push_back(std::move(out_measure));
    }
    out.tracks.push_back(std::move(track));
    return out;
}

struct ConcertKey {
    int fifths{0};
    bool major{true};
};

struct KeyResolution {
    std::vector<ConcertKey> keys;
    int unknown_count{0};
    std::string error;
};

// 各所选轨的写谱 key 换算成实调后必须一致（GP5 共享 MeasureHeader）；key 缺失（nullopt）不算
// 冲突而是未知：有其它已知轨时用已知实调，否则沿用上一小节实调，首小节用 C 大调占位。
KeyResolution resolve_concert_keys(const assemble::ScoreDocument& document,
                                   const std::vector<const assemble::Track*>& tracks) {
    KeyResolution out;
    out.keys.resize(document.measures.size());
    for (std::size_t measure_index = 0; measure_index < document.measures.size(); ++measure_index) {
        const int number = static_cast<int>(measure_index) + 1;
        bool has_known = false;
        ConcertKey known;
        const assemble::Track* known_track = nullptr;
        int present_unknown = 0;
        for (const assemble::Track* track : tracks) {
            const assemble::TrackMeasure& track_measure = track->measures[measure_index];
            if (!track_measure.present || track_measure.staves.empty()) {
                continue;
            }
            const int shift = transpose_key_fifths_shift(track->header.transpose_semitones);
            for (const assemble::StaffMeasure& staff_measure : track_measure.staves) {
                if (!staff_measure.key.has_value()) {
                    ++present_unknown;
                    continue;
                }
                const int concert_fifths = staff_measure.key->fifths + shift;
                if (concert_fifths < -7 || concert_fifths > 7) {
                    out.error = track_prefix(*track) + "measure " + std::to_string(number) +
                                ": 实调 fifths=" + std::to_string(concert_fifths) + "（写谱 " +
                                std::to_string(staff_measure.key->fifths) + " + 移调 " +
                                std::to_string(shift) + "）超出 GP5 的 -7..7";
                    return out;
                }
                const ConcertKey candidate{concert_fifths, staff_measure.key->major};
                if (!has_known) {
                    has_known = true;
                    known = candidate;
                    known_track = track;
                } else if (candidate.fifths != known.fifths || candidate.major != known.major) {
                    out.error = "measure " + std::to_string(number) + ": 实调 key 冲突：track '" +
                                known_track->header.id +
                                "' (fifths=" + std::to_string(known.fifths) +
                                ", major=" + std::to_string(known.major ? 1 : 0) + ") 与 track '" +
                                track->header.id + "' (fifths=" + std::to_string(candidate.fifths) +
                                ", major=" + std::to_string(candidate.major ? 1 : 0) +
                                ")（GP5 MeasureHeader 跨轨共享，不能按轨各写调号）";
                    return out;
                }
            }
        }
        if (has_known) {
            out.keys[measure_index] = known;
            out.unknown_count += present_unknown;
        } else {
            out.keys[measure_index] =
                measure_index > 0 ? out.keys[measure_index - 1] : ConcertKey{0, true};
            out.unknown_count += present_unknown > 0 ? present_unknown : 1;
        }
    }
    return out;
}

// TAB 轨：真实 tab 位置 → GP5 弦号（真实调弦，不套虚拟网格）。
std::optional<std::string> project_tab_beat(const assemble::Track& track, int measure_number,
                                            int beat_index, const assemble::Beat& beat,
                                            Gp5Beat& out_beat) {
    for (const assemble::Note& note : beat.notes) {
        if (!note.tab.has_value()) {
            return beat_prefix(track, measure_number, beat_index) + "TAB 轨 note 缺 tab";
        }
        Gp5Note out_note;
        out_note.string = gp_string_for_tab(note.tab->string, track.header.string_count);
        out_note.fret = note.tab->fret;
        out_note.kind = note.kind;
        out_note.ghost = note.ghost;
        out_note.slides = note.slides;
        out_beat.notes.push_back(std::move(out_note));
    }
    sort_notes(out_beat.notes);
    return std::nullopt;
}

// staff-only 轨：写谱音高 + 移调 → 实音 → 虚拟 7 弦网格。tie 沿用上一拍同音高的弦位，
// 保证 GP5 tie 落在同弦；其余音按音高升序贪心占用未用弦。
std::optional<std::string> project_virtual_beat(const assemble::Track& track, int measure_number,
                                                int beat_index, const assemble::Beat& beat,
                                                std::map<int, VirtualMapping>& previous,
                                                Gp5Beat& out_beat) {
    const std::string where = beat_prefix(track, measure_number, beat_index);
    std::vector<std::pair<int, const assemble::Note*>> ordered;
    ordered.reserve(beat.notes.size());
    for (const assemble::Note& note : beat.notes) {
        if (!note.written_pitch.has_value() || !common::pitch_valid(*note.written_pitch)) {
            return where + "canonical note 缺有效 written_pitch，无法投影实音";
        }
        if (!note.slides.empty()) {
            return where +
                   "staff-only 轨滑音在虚拟 7 弦网格上无确定弦位映射（T05 未验证，显式拒绝）";
        }
        const int sounding = note.written_pitch->midi + track.header.transpose_semitones;
        if (sounding < 0 || sounding > 127) {
            return where + "发声音高 " + std::to_string(sounding) +
                   " 超出虚拟 7 弦网格覆盖范围 MIDI 0..127";
        }
        ordered.emplace_back(sounding, &note);
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const auto& left, const auto& right) { return left.first < right.first; });
    std::array<bool, 8> used{};
    std::vector<VirtualMapping> mapping(ordered.size());
    std::vector<bool> assigned(ordered.size(), false);
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        if (ordered[index].second->kind != assemble::NoteKind::kTie) {
            continue;
        }
        const auto found = previous.find(ordered[index].first);
        if (found == previous.end()) {
            return where + "tie 在虚拟网格上找不到同音高前拍弦位";
        }
        if (used[static_cast<std::size_t>(found->second.string)]) {
            return where + "tie 音高与前拍同弦冲突";
        }
        used[static_cast<std::size_t>(found->second.string)] = true;
        mapping[index] = found->second;
        assigned[index] = true;
    }
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        if (assigned[index]) {
            continue;
        }
        const auto mapped = map_virtual_pitch(ordered[index].first, used);
        if (!mapped.has_value()) {
            return where + "发声音高 " + std::to_string(ordered[index].first) +
                   " 在虚拟 7 弦网格上无可用弦（同拍已占用弦；GP5 不允许同拍同弦重复，"
                   "T05 未验证和弦映射）";
        }
        used[static_cast<std::size_t>(mapped->string)] = true;
        mapping[index] = *mapped;
        assigned[index] = true;
    }
    previous.clear();
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        const assemble::Note& note = *ordered[index].second;
        Gp5Note out_note;
        out_note.string = mapping[index].string;
        out_note.fret = mapping[index].fret;
        out_note.kind = note.kind;
        out_note.ghost = note.ghost;
        out_note.slides = note.slides;
        out_beat.notes.push_back(std::move(out_note));
        previous[ordered[index].first] = mapping[index];
    }
    sort_notes(out_beat.notes);
    return std::nullopt;
}

common::Result<Gp5Projection> project_canonical(const assemble::ScoreDocument& document,
                                                std::span<const common::TrackId> write_tracks) {
    auto resolved = resolve_write_tracks(document, write_tracks);
    if (!resolved) {
        return resolved.error();
    }
    const std::vector<const assemble::Track*>& tracks = resolved.value();
    if (tracks.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, "没有可写出的轨");
    }
    Gp5Projection out;
    const KeyResolution keys = resolve_concert_keys(document, tracks);
    if (!keys.error.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, keys.error);
    }
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const assemble::Measure& shared = document.measures[index];
        Gp5MeasureHeader header;
        header.time_beats = shared.time_beats;
        header.time_beat_type = shared.time_beat_type;
        header.key_fifths = keys.keys[index].fifths;
        header.key_major = keys.keys[index].major;
        header.barline = shared.barline;
        header.repeat_open = shared.repeat_open;
        header.repeat_close = shared.repeat_close;
        header.repeat_alternative = shared.repeat_alternative;
        out.headers.push_back(header);
    }
    if (keys.unknown_count > 0) {
        const std::string message =
            "实调 key 有 " + std::to_string(keys.unknown_count) +
            " 处未知（所选轨写谱 key 缺失或该小节缺席），已按其它所选轨/上一小节/C 大调占位写出";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"key_unknown", message});
    }
    for (std::size_t track_index = 0; track_index < tracks.size(); ++track_index) {
        const assemble::Track& track = *tracks[track_index];
        Gp5Track out_track;
        out_track.id = track.header.id;
        out_track.name = track.header.name.empty() ? track.header.id : track.header.name;
        const bool tablature = track.header.string_count > 0;
        out_track.tablature = tablature;
        if (tablature) {
            out_track.string_count = track.header.string_count;
            out_track.tuning = track.header.tuning;
            out_track.fret_count = track.header.fret_count;
            out_track.clef_transpose = track.header.clef_transpose;
            out_track.clef_transpose_secondary =
                !track.header.tuning.empty() && track.header.tuning.front() < 35 ? 12 : 0;
        } else {
            out_track.string_count = kVirtualStringCount;
            for (int index = kVirtualStringCount - 1; index >= 0; --index) {
                out_track.tuning.push_back(kVirtualTuningHighToLow[index]);
            }
            out_track.fret_count = kVirtualFretCount;
            if (track.staves.size() == 2) {
                // 双谱表轨（T25）：GP5 以 primary!=secondary 显示大谱表；校验已限定上 treble
                // (0) / 下 bass (12)。voice1=staff0、voice2=staff1。
                out_track.clef_transpose = 0;
                out_track.clef_transpose_secondary = 12;
            } else {
                // 非 TAB 单谱表轨：concert 谱面（primary == secondary）；T05 仅验证 0/0 读回。
                out_track.clef_transpose = track.header.clef_transpose;
                out_track.clef_transpose_secondary = track.header.clef_transpose;
            }
        }
        out_track.channel = kChannelPairs[track_index].first;
        out_track.effect_channel = kChannelPairs[track_index].second;
        const std::optional<int> program = resolve_program(track.header);
        if (!program.has_value()) {
            return common::make_error(
                ErrorCode::kWriteFailed,
                track_prefix(track) + "instrument '" +
                    std::string(common::instrument_name(track.header.instrument)) +
                    "' 没有可用的 GM program 缺省，需显式 program");
        }
        out_track.program = *program;
        std::array<std::map<int, VirtualMapping>, 2> previous;
        for (std::size_t measure_index = 0; measure_index < document.measures.size();
             ++measure_index) {
            Gp5TrackMeasure out_measure;
            const assemble::TrackMeasure& track_measure = track.measures[measure_index];
            const auto project_staff =
                [&](const assemble::StaffMeasure& staff_measure,
                    std::map<int, VirtualMapping>& staff_previous,
                    std::vector<Gp5Beat>& out_beats) -> std::optional<std::string> {
                const std::vector<bool> hammer =
                    hammer_flags(static_cast<int>(staff_measure.beats.size()), staff_measure.slurs);
                for (std::size_t beat_index = 0; beat_index < staff_measure.beats.size();
                     ++beat_index) {
                    const assemble::Beat& beat = staff_measure.beats[beat_index];
                    Gp5Beat out_beat;
                    out_beat.duration = beat.duration;
                    out_beat.dotted = beat.dotted;
                    out_beat.kind = beat.kind;
                    out_beat.text = beat.text;
                    out_beat.hammer = hammer[beat_index];
                    if (beat.kind == assemble::BeatKind::kNormal) {
                        const std::optional<std::string> error =
                            tablature
                                ? project_tab_beat(track, static_cast<int>(measure_index) + 1,
                                                   static_cast<int>(beat_index), beat, out_beat)
                                : project_virtual_beat(track, static_cast<int>(measure_index) + 1,
                                                       static_cast<int>(beat_index), beat,
                                                       staff_previous, out_beat);
                        if (error.has_value()) {
                            return error;
                        }
                    } else {
                        staff_previous.clear();
                    }
                    out_beats.push_back(std::move(out_beat));
                }
                return std::nullopt;
            };
            if (track_measure.present && !track_measure.staves.empty()) {
                if (const auto error =
                        project_staff(track_measure.staves[0], previous[0], out_measure.beats);
                    error.has_value()) {
                    return common::make_error(ErrorCode::kWriteFailed, *error);
                }
                if (!tablature && track_measure.staves.size() == 2) {
                    if (const auto error =
                            project_staff(track_measure.staves[1], previous[1], out_measure.voice2);
                        error.has_value()) {
                        return common::make_error(ErrorCode::kWriteFailed, *error);
                    }
                } else {
                    previous[1].clear();
                }
            } else {
                // 缺席小节：GP5 每轨每小节必有 measure body，写 0 beat（不补休止/音符）。
                previous[0].clear();
                previous[1].clear();
            }
            out_track.measures.push_back(std::move(out_measure));
        }
        out.tracks.push_back(std::move(out_track));
    }
    return out;
}

} // namespace

common::Result<Gp5Projection> project_gp5(const assemble::ScoreDocument& document,
                                          std::span<const common::TrackId> write_tracks) {
    if (document.tracks.empty()) {
        return project_legacy(document);
    }
    return project_canonical(document, write_tracks);
}

} // namespace aiaomr::writers::detail
