#include "gpif.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../track_select.hpp"
#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/pitch.hpp"

// GP7 投影（ScoreDocument -> GPIF 值对象）；XML/PartConfiguration 生成见 gpif_xml.cpp。
// 设计口径（已用 alphaTab 1.9.0 + MuseScore 4.7.8 原型验证）：
//   - TAB 轨（track.header.string_count > 0）：Note 写 String=tab.string-1（GPIF 0 基、tuning
//     低→高）/Fret=tab.fret；读取器用 tuning[string]+fret 得实音。
//   - 非 TAB 轨：Note 只写 ConcertPitch/TransposedPitch/Octave/Tone/Midi（pitched-only），
//     不受固定虚拟弦域限制；Staff 仍写 Tuning 占位（GPIF/读取器需要）。
//   - 移调：Track/Transpose = transpose_semitones（alphaTab displayTranspositionPitch）；
//     实音 sounding = written + transpose；ConcertPitch/Midi/Octave+Tone 用 sounding，
//     TransposedPitch 用写谱拼写（displayValue = realValue - displayTranspositionPitch）。
//   - tie：canonical NoteKind::kTie 是延续音；在同 track/staff/voice 的紧邻前一拍找同音高
//     （TAB 轨按同弦同品）起点，写 Note 级 <Tie origin/destination>（链中间音两者都 true）。
//   - slur：GP7/8 的乐句 slur 是 Beat 级 <Legato origin/destination> 链（起点 T/F、中间 T/T、
//     终点 F/T），不是 <Slur> 节点；canonical SlurSpan 的 from/to 是 staff_measure.beats 的
//     下标（扁平数组，可能混多 voice）；要求端点 beat 的 voice 相同，只对 [from,to] 内该
//     voice 的拍标 Legato（中间夹着的其他 voice 拍跳过）。所有 SlurKind 都按乐句 legato 写
//     （不写 HopoOrigin/HopoDestination；TAB HOPO 技法另议）。多条链按布尔 OR 合并：共享
//     端点（[0,2]+[2,4]）是正常连续链，区间内部重叠（[0,3]+[2,5]，GPIF 每 voice 同时只能
//     表示一条链）合并并记 slur_overlap_merged lossy；端点 voice 不同 -> slur_unrepresented；
//     非法范围 -> slur_invalid。
// 表达不了的内容（ghost/slide/dead/barline/repeat/未匹配 tie 等）逐条记 warning + LossyReason；
// 未知谱号/非 TAB 调弦占位只 warning（lead 口径）。

namespace aiaomr::writers::detail {
namespace {

constexpr std::array<int, 6> kDefaultTuning = {40, 45, 50, 55, 59, 64};

// ---- 旧单轨文档（tracks 为空） ----

// 按旧单轨兼容口径合成一条 TAB 轨（历史单轨约定 id/name/program：bass/Bass/33；
// clef_transpose 作为显示移调；缺 written_pitch/tab 时由 string/fret 与 tuning 推导）。
// canonical 文档不走这里。
assemble::Track synthesize_legacy(const assemble::ScoreDocument& document) {
    const assemble::ScoreHeader& header = document.header;
    assemble::Track track;
    track.header.id = "bass";
    track.header.name = "Bass";
    track.header.instrument = common::Instrument::kBass;
    track.header.transpose_semitones = header.clef_transpose;
    track.header.string_count = header.string_count;
    track.header.tuning = header.tuning;
    track.header.fret_count = header.fret_count;
    track.header.clef_transpose = header.clef_transpose;
    track.header.program = 33;
    assemble::Staff staff;
    staff.index = 0;
    staff.clef = header.clef_transpose < 0 ? skeleton::Clef::kBass : skeleton::Clef::kTreble;
    track.staves.push_back(staff);
    for (const assemble::Measure& measure : document.measures) {
        assemble::TrackMeasure track_measure;
        track_measure.measure_index = measure.index;
        track_measure.present = true;
        assemble::StaffMeasure staff_measure;
        staff_measure.clef = measure.clef;
        staff_measure.key = assemble::KeySignature{measure.key_fifths, measure.key_major};
        staff_measure.slurs = measure.slurs;
        staff_measure.beats = measure.beats;
        if (header.string_count > 0) {
            for (assemble::Beat& beat : staff_measure.beats) {
                for (assemble::Note& note : beat.notes) {
                    if (!note.tab.has_value()) {
                        note.tab = common::TabPosition{note.string, note.fret};
                    }
                }
            }
        }
        track_measure.staves.push_back(std::move(staff_measure));
        track.measures.push_back(std::move(track_measure));
    }
    return track;
}

struct KeyResolution {
    std::vector<WrittenKey> keys;
    int unknown_count{0};
    int conflict_count{0};              // 与每小节首个 known key 不同的 known key 次数
    std::vector<int> conflict_measures; // 受影响小节号（1-based、升序）
    WrittenKey first_conflict_known{};
    WrittenKey first_conflict_other{};
    bool has_first_conflict{false};
    std::string error;
};

// GPIF 的 Key 在 MasterBar 上跨轨共享：同一小节多个 known key 不同时按遍历顺序保留第一个
// known key 写 MasterBar，其余记 key_conflict（lossy）不 E_WRITE；fifths 超 -7..7 仍是非法
// 输入 E_WRITE。缺失按其它所选轨/上一小节/C 大调占位并记 key_unknown。
KeyResolution resolve_written_keys(const assemble::ScoreDocument& document,
                                   const std::vector<const assemble::Track*>& tracks) {
    KeyResolution out;
    out.keys.resize(document.measures.size());
    for (std::size_t measure_index = 0; measure_index < document.measures.size(); ++measure_index) {
        const int number = static_cast<int>(measure_index) + 1;
        bool has_known = false;
        WrittenKey known;
        int present_unknown = 0;
        for (const assemble::Track* track : tracks) {
            const assemble::TrackMeasure& track_measure = track->measures[measure_index];
            if (!track_measure.present || track_measure.staves.empty()) {
                continue;
            }
            for (const assemble::StaffMeasure& staff_measure : track_measure.staves) {
                if (!staff_measure.key.has_value()) {
                    ++present_unknown;
                    continue;
                }
                const int written_fifths = staff_measure.key->fifths;
                if (written_fifths < -7 || written_fifths > 7) {
                    out.error =
                        "track '" + track->header.id + "': measure " + std::to_string(number) +
                        ": 写谱 fifths=" + std::to_string(written_fifths) + " 超出 GP7 的 -7..7";
                    return out;
                }
                const WrittenKey candidate{written_fifths, staff_measure.key->major};
                if (!has_known) {
                    has_known = true;
                    known = candidate;
                } else if (candidate.fifths != known.fifths || candidate.major != known.major) {
                    ++out.conflict_count;
                    if (out.conflict_measures.empty() || out.conflict_measures.back() != number) {
                        out.conflict_measures.push_back(number);
                    }
                    if (!out.has_first_conflict) {
                        out.has_first_conflict = true;
                        out.first_conflict_known = known;
                        out.first_conflict_other = candidate;
                    }
                }
            }
        }
        if (has_known) {
            out.keys[measure_index] = known;
            out.unknown_count += present_unknown;
        } else {
            out.keys[measure_index] =
                measure_index > 0 ? out.keys[measure_index - 1] : WrittenKey{0, true};
            out.unknown_count += present_unknown > 0 ? present_unknown : 1;
        }
    }
    return out;
}

} // namespace

std::vector<std::string> validate_gp7_format(const assemble::ScoreDocument& document,
                                             std::span<const common::TrackId> write_tracks) {
    std::vector<std::string> errors;
    if (document.header.tempo < 30 || document.header.tempo > 320) {
        errors.push_back("tempo 必须在 30..320");
    }
    if (document.tracks.empty()) {
        if (!write_tracks.empty()) {
            errors.push_back("write_tracks: 旧单轨文档（tracks 为空）不支持选择写出轨");
        }
        const assemble::ScoreHeader& header = document.header;
        if (header.string_count < 0) {
            errors.push_back("string_count 为负");
        } else if (header.string_count > 0) {
            if (static_cast<int>(header.tuning.size()) != header.string_count) {
                errors.push_back("tuning 长度与 string_count 不一致");
            }
            for (std::size_t index = 1; index < header.tuning.size(); ++index) {
                if (header.tuning[index] <= header.tuning[index - 1]) {
                    errors.push_back("tuning 必须严格递增（低音弦在前）");
                    break;
                }
            }
            for (const int midi : header.tuning) {
                if (midi < 0 || midi > 127) {
                    errors.push_back("tuning 的 MIDI 值必须在 0..127");
                    break;
                }
            }
            if (header.fret_count < 0 || header.fret_count > 36) {
                errors.push_back("fret_count 必须在 0..36");
            }
        } else if (!header.tuning.empty()) {
            errors.push_back("string_count=0 但 tuning 非空");
        }
        if (header.clef_transpose < -24 || header.clef_transpose > 24) {
            errors.push_back("clef_transpose 必须在 -24..24");
        }
        return errors;
    }
    auto resolved = resolve_write_tracks(document, write_tracks);
    if (!resolved) {
        // 未知 TrackId / target 缺失：assemble::validate_score 已报同一条错误，不重复追加。
        return errors;
    }
    for (const assemble::Track* track : resolved.value()) {
        const std::string where = "track '" + track->header.id + "': ";
        if (track->header.program.has_value()) {
            if (*track->header.program < 0 || *track->header.program > 127) {
                errors.push_back(where + "program 必须在 0..127");
            }
        } else if (!resolve_program(track->header).has_value()) {
            errors.push_back(where + "instrument '" +
                             std::string(common::instrument_name(track->header.instrument)) +
                             "' 没有可用的 GM program 缺省，需显式 program");
        }
    }
    return errors;
}

common::Result<Gp7Projection> project_gp7(const assemble::ScoreDocument& document,
                                          std::span<const common::TrackId> write_tracks) {
    const bool legacy = document.tracks.empty();
    std::vector<const assemble::Track*> tracks;
    std::optional<assemble::Track> legacy_track;
    if (legacy) {
        legacy_track = synthesize_legacy(document);
        tracks.push_back(&*legacy_track);
    } else {
        auto resolved = resolve_write_tracks(document, write_tracks);
        if (!resolved) {
            return resolved.error();
        }
        tracks = resolved.take();
    }
    if (tracks.empty()) {
        return common::make_error(common::ErrorCode::kWriteFailed, "没有可写出的轨");
    }
    Gp7Projection out;
    KeyResolution keys = resolve_written_keys(document, tracks);
    if (!keys.error.empty()) {
        return common::make_error(common::ErrorCode::kWriteFailed, keys.error);
    }
    out.keys = std::move(keys.keys);
    if (keys.unknown_count > 0) {
        const std::string message =
            "写谱 key 有 " + std::to_string(keys.unknown_count) +
            " 处未知（所选轨写谱 key 缺失或该小节缺席），已按其它所选轨/上一小节/C 大调占位写出";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"key_unknown", message});
    }
    if (keys.conflict_count > 0) {
        constexpr std::size_t kMaxMeasuresShown = 6;
        std::string measure_list;
        for (std::size_t index = 0;
             index < keys.conflict_measures.size() && index < kMaxMeasuresShown; ++index) {
            if (!measure_list.empty()) {
                measure_list += "、";
            }
            measure_list += std::to_string(keys.conflict_measures[index]);
        }
        if (keys.conflict_measures.size() > kMaxMeasuresShown) {
            measure_list += " 等 " + std::to_string(keys.conflict_measures.size()) + " 个小节";
        } else {
            measure_list += " ";
        }
        const std::string message =
            "写谱 key 冲突：小节 " + measure_list +
            "有多个不同写谱 key（首个 fifths=" + std::to_string(keys.first_conflict_known.fifths) +
            ", major=" + std::to_string(keys.first_conflict_known.major ? 1 : 0) +
            "；另有 fifths=" + std::to_string(keys.first_conflict_other.fifths) +
            ", major=" + std::to_string(keys.first_conflict_other.major ? 1 : 0) +
            "）；GP7 MasterBar Key 只能全轨共享，按每小节第一个 known key 写出，其余 staff 调号"
            "未写出（共 " +
            std::to_string(keys.conflict_count) + " 处）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"key_conflict", message});
    }

    int clef_unknown_count = 0;
    int slur_unrepresented_count = 0;
    int slur_invalid_count = 0;
    int slur_overlap_groups = 0;
    int slur_overlap_spans = 0;
    int ghost_count = 0;
    int slide_count = 0;
    int dead_count = 0;
    int tie_unmatched_count = 0;
    std::vector<std::string> tuning_placeholder_tracks;

    for (const assemble::Track* track_pointer : tracks) {
        const assemble::Track& track = *track_pointer;
        const assemble::TrackHeader& header = track.header;
        ProjectTrack projected;
        projected.id = header.id;
        projected.name = header.name.empty() ? header.id : header.name;
        projected.instrument = header.instrument;
        projected.transpose = header.transpose_semitones;
        projected.fret_count = header.fret_count;
        projected.tablature = header.string_count > 0;
        if (!header.tuning.empty()) {
            projected.tuning = header.tuning;
        } else {
            projected.tuning.assign(kDefaultTuning.begin(), kDefaultTuning.end());
            if (!projected.tablature) {
                tuning_placeholder_tracks.push_back(header.id);
            }
        }
        const std::optional<int> program = resolve_program(header);
        if (!program.has_value()) {
            return common::make_error(common::ErrorCode::kWriteFailed,
                                      "track '" + header.id + "': instrument '" +
                                          std::string(common::instrument_name(header.instrument)) +
                                          "' 没有可用的 GM program 缺省，需显式 program");
        }
        projected.program = *program;
        const int staff_count = static_cast<int>(track.staves.size());
        projected.staff_count = staff_count;
        const std::size_t measure_count = document.measures.size();
        projected.bars.resize(measure_count);
        std::vector<skeleton::Clef> current_clef(static_cast<std::size_t>(staff_count),
                                                 skeleton::Clef::kTreble);
        for (int staff_index = 0; staff_index < staff_count; ++staff_index) {
            skeleton::Clef initial = track.staves[static_cast<std::size_t>(staff_index)].clef;
            if (initial == skeleton::Clef::kUnknown) {
                initial = legacy ? (header.clef_transpose < 0 ? skeleton::Clef::kBass
                                                              : skeleton::Clef::kTreble)
                                 : skeleton::Clef::kTreble;
            }
            current_clef[static_cast<std::size_t>(staff_index)] = initial;
        }

        for (std::size_t measure_index = 0; measure_index < measure_count; ++measure_index) {
            const assemble::TrackMeasure& track_measure = track.measures[measure_index];
            const int number = static_cast<int>(measure_index) + 1;
            const int key_fifths = out.keys[measure_index].fifths;
            projected.bars[measure_index].resize(static_cast<std::size_t>(staff_count));
            for (int staff_index = 0; staff_index < staff_count; ++staff_index) {
                ProjectBar& out_bar =
                    projected.bars[measure_index][static_cast<std::size_t>(staff_index)];
                out_bar.clef = current_clef[static_cast<std::size_t>(staff_index)];
                if (!track_measure.present ||
                    staff_index >= static_cast<int>(track_measure.staves.size())) {
                    continue;
                }
                const assemble::StaffMeasure& staff_measure =
                    track_measure.staves[static_cast<std::size_t>(staff_index)];
                skeleton::Clef clef = staff_measure.clef;
                if (clef == skeleton::Clef::kUnknown) {
                    if (!legacy) {
                        ++clef_unknown_count;
                    }
                    clef =
                        header.clef_transpose < 0 ? skeleton::Clef::kBass : skeleton::Clef::kTreble;
                }
                current_clef[static_cast<std::size_t>(staff_index)] = clef;
                out_bar.clef = clef;

                // slur -> Beat 级 Legato 链：from/to 是 staff_measure.beats 下标（扁平数组，可能
                // 混多 voice）。要求端点 from/to 的 voice 相同；只对 [from,to] 内 voice==端点
                // voice 的拍标 Legato（起点 T/F、中间同 voice T/T、终点 F/T），中间夹着的其他
                // voice 拍跳过（读取器沿该 voice 自己的前一拍连链）。所有 SlurKind 都写 Legato；
                // 不写 Hopo*。
                std::vector<bool> legato_origin(staff_measure.beats.size(), false);
                std::vector<bool> legato_destination(staff_measure.beats.size(), false);
                struct SlurRange {
                    int from{0};
                    int to{0};
                    int voice{0};
                };
                std::vector<SlurRange> valid_slurs;
                for (const assemble::SlurSpan& slur : staff_measure.slurs) {
                    const int from = slur.from_beat;
                    const int to = slur.to_beat;
                    if (from < 0 || to <= from ||
                        to >= static_cast<int>(staff_measure.beats.size())) {
                        ++slur_invalid_count;
                        continue;
                    }
                    const int voice = staff_measure.beats[static_cast<std::size_t>(from)].voice;
                    if (staff_measure.beats[static_cast<std::size_t>(to)].voice != voice) {
                        ++slur_unrepresented_count;
                        continue;
                    }
                    for (int index = from; index <= to; ++index) {
                        if (staff_measure.beats[static_cast<std::size_t>(index)].voice != voice) {
                            continue;
                        }
                        const std::size_t position = static_cast<std::size_t>(index);
                        if (index < to) {
                            legato_origin[position] = true;
                        }
                        if (index > from) {
                            legato_destination[position] = true;
                        }
                    }
                    valid_slurs.push_back(SlurRange{from, to, voice});
                }
                // 同端点 voice 的区间内部相交（next.from < 当前组最大 to）会被 OR 合并成一条
                // 连续链（GPIF Legato 每 voice 同时只能表示一条链）；仅共享端点（next.from ==
                // 最大 to，如 [0,2]+[2,4]）是正常连续链，不算重叠、不记 lossy。
                std::sort(valid_slurs.begin(), valid_slurs.end(),
                          [](const SlurRange& left, const SlurRange& right) {
                              if (left.voice != right.voice) {
                                  return left.voice < right.voice;
                              }
                              if (left.from != right.from) {
                                  return left.from < right.from;
                              }
                              return left.to < right.to;
                          });
                for (std::size_t index = 0; index < valid_slurs.size();) {
                    std::size_t group_end = index + 1;
                    int group_max_to = valid_slurs[index].to;
                    while (group_end < valid_slurs.size() &&
                           valid_slurs[group_end].voice == valid_slurs[index].voice &&
                           valid_slurs[group_end].from < group_max_to) {
                        group_max_to = std::max(group_max_to, valid_slurs[group_end].to);
                        ++group_end;
                    }
                    if (group_end - index > 1) {
                        ++slur_overlap_groups;
                        slur_overlap_spans += static_cast<int>(group_end - index);
                    }
                    index = group_end;
                }

                std::array<std::vector<std::pair<std::size_t, const assemble::Beat*>>, 4>
                    beats_by_voice;
                for (std::size_t beat_index = 0; beat_index < staff_measure.beats.size();
                     ++beat_index) {
                    const assemble::Beat& beat = staff_measure.beats[beat_index];
                    if (beat.voice < 0 || beat.voice > 3) {
                        return common::make_error(common::ErrorCode::kWriteFailed,
                                                  "track '" + header.id + "': measure " +
                                                      std::to_string(number) + " beat " +
                                                      std::to_string(beat_index + 1) +
                                                      ": beat.voice=" + std::to_string(beat.voice) +
                                                      " 超出 GP7 每 bar 最多 4 声部（0..3）");
                    }
                    beats_by_voice[static_cast<std::size_t>(beat.voice)].push_back(
                        {beat_index, &beat});
                }
                for (int voice = 0; voice < 4; ++voice) {
                    for (const std::pair<std::size_t, const assemble::Beat*>& entry :
                         beats_by_voice[static_cast<std::size_t>(voice)]) {
                        const assemble::Beat& beat = *entry.second;
                        ProjectBeat out_beat;
                        out_beat.duration = beat.duration;
                        out_beat.dotted = beat.dotted;
                        out_beat.legato_origin = legato_origin[entry.first];
                        out_beat.legato_destination = legato_destination[entry.first];
                        if (beat.kind == assemble::BeatKind::kEmpty) {
                            // kEmpty 与 kRest 在 GPIF 都是无 Notes 的 Beat；用 FreeText 标记占位，
                            // 让读回者能区分"没读出"与明确休止。
                            out_beat.text = beat.text.empty() ? "UNREADABLE" : beat.text;
                        } else {
                            out_beat.text = beat.text;
                        }
                        if (beat.kind == assemble::BeatKind::kNormal) {
                            for (const assemble::Note& note : beat.notes) {
                                if (note.ghost) {
                                    ++ghost_count;
                                }
                                if (!note.slides.empty()) {
                                    ++slide_count;
                                }
                                if (note.kind == assemble::NoteKind::kDead) {
                                    ++dead_count;
                                }
                                const bool has_written = note.written_pitch.has_value() &&
                                                         common::pitch_valid(*note.written_pitch);
                                common::Pitch written_spelling;
                                int written_midi = 0;
                                if (has_written) {
                                    written_spelling = *note.written_pitch;
                                    written_midi = written_spelling.midi;
                                }
                                ProjectNote out_note;
                                out_note.kind = note.kind;
                                if (projected.tablature) {
                                    if (!note.tab.has_value()) {
                                        return common::make_error(
                                            common::ErrorCode::kWriteFailed,
                                            "track '" + header.id + "': measure " +
                                                std::to_string(number) +
                                                ": TAB 轨 note 缺 tab（canonical 需 tab 位置）");
                                    }
                                    const common::TabPosition tab = *note.tab;
                                    if (tab.string < 1 ||
                                        tab.string > static_cast<int>(projected.tuning.size())) {
                                        return common::make_error(
                                            common::ErrorCode::kWriteFailed,
                                            "track '" + header.id + "': measure " +
                                                std::to_string(number) + ": tab.string=" +
                                                std::to_string(tab.string) + " 越界");
                                    }
                                    const int sounding =
                                        projected.tuning[static_cast<std::size_t>(tab.string - 1)] +
                                        tab.fret;
                                    if (sounding < 0 || sounding > 127) {
                                        return common::make_error(
                                            common::ErrorCode::kWriteFailed,
                                            "track '" + header.id + "': measure " +
                                                std::to_string(number) + ": 发声音高 " +
                                                std::to_string(sounding) + " 越界（tuning+fret）");
                                    }
                                    if (!has_written || legacy) {
                                        // 旧单轨文档以 string/fret + clef_transpose 为准：
                                        // 由 tab 回推写谱音高，保证 displayValue 自洽。
                                        written_midi = sounding - projected.transpose;
                                        const auto spelled =
                                            common::pitch_from_midi(written_midi, key_fifths);
                                        if (!spelled.has_value()) {
                                            return common::make_error(
                                                common::ErrorCode::kWriteFailed,
                                                "track '" + header.id + "': measure " +
                                                    std::to_string(number) + ": 写谱音高 " +
                                                    std::to_string(written_midi) +
                                                    " 越界（由 tab 推导）");
                                        }
                                        written_spelling = *spelled;
                                    }
                                    out_note.sounding = sounding;
                                    out_note.written = written_midi;
                                    out_note.string = tab.string - 1;
                                    out_note.fret = tab.fret;
                                } else {
                                    if (!has_written) {
                                        return common::make_error(
                                            common::ErrorCode::kWriteFailed,
                                            "track '" + header.id + "': measure " +
                                                std::to_string(number) +
                                                ": 非 TAB 轨 note 缺 written_pitch");
                                    }
                                    const int sounding = written_midi + projected.transpose;
                                    if (sounding < 0 || sounding > 127) {
                                        return common::make_error(
                                            common::ErrorCode::kWriteFailed,
                                            "track '" + header.id + "': measure " +
                                                std::to_string(number) + ": 发声音高 " +
                                                std::to_string(sounding) + " 越界");
                                    }
                                    out_note.sounding = sounding;
                                    out_note.written = written_midi;
                                    out_note.string = -1;
                                    out_note.fret = 0;
                                }
                                out_note.transposed = written_spelling;
                                if (projected.transpose == 0) {
                                    out_note.concert = written_spelling;
                                } else {
                                    const auto concert =
                                        common::pitch_from_midi(out_note.sounding, key_fifths);
                                    if (!concert.has_value()) {
                                        return common::make_error(
                                            common::ErrorCode::kWriteFailed,
                                            "track '" + header.id + "': measure " +
                                                std::to_string(number) + ": 实音 " +
                                                std::to_string(out_note.sounding) + " 无法拼写");
                                    }
                                    out_note.concert = *concert;
                                }
                                out_beat.notes.push_back(std::move(out_note));
                            }
                        }
                        out_bar.voices[static_cast<std::size_t>(voice)].push_back(
                            std::move(out_beat));
                    }
                }
            }
        }

        // tie：逐 staff/voice 顺序扫描（跨小节保持，rest/empty 清空），给延续音找紧邻前一拍
        // 的起点；TAB 轨按同弦同品、非 TAB 轨按同写谱音高（与 assemble validate 口径一致）。
        for (int staff_index = 0; staff_index < staff_count; ++staff_index) {
            std::array<std::vector<ProjectNote*>, 4> previous;
            for (std::size_t measure_index = 0; measure_index < measure_count; ++measure_index) {
                ProjectBar& bar =
                    projected.bars[measure_index][static_cast<std::size_t>(staff_index)];
                for (int voice = 0; voice < 4; ++voice) {
                    for (ProjectBeat& beat : bar.voices[static_cast<std::size_t>(voice)]) {
                        if (beat.notes.empty()) {
                            previous[static_cast<std::size_t>(voice)].clear();
                            continue;
                        }
                        std::vector<ProjectNote*> next;
                        for (ProjectNote& note : beat.notes) {
                            bool matched = false;
                            if (note.kind == assemble::NoteKind::kTie) {
                                for (ProjectNote* candidate :
                                     previous[static_cast<std::size_t>(voice)]) {
                                    const bool same = projected.tablature
                                                          ? (candidate->string == note.string &&
                                                             candidate->fret == note.fret)
                                                          : (candidate->written == note.written);
                                    if (!same) {
                                        continue;
                                    }
                                    candidate->tie_origin = true;
                                    note.tie_destination = true;
                                    matched = true;
                                    break;
                                }
                                if (!matched) {
                                    ++tie_unmatched_count;
                                }
                            }
                            if (note.kind == assemble::NoteKind::kNormal ||
                                (note.kind == assemble::NoteKind::kTie && matched)) {
                                next.push_back(&note);
                            }
                        }
                        previous[static_cast<std::size_t>(voice)] = std::move(next);
                    }
                }
            }
        }
        out.tracks.push_back(std::move(projected));
    }

    // 非 TAB 轨缺调弦：GPIF 仍需 Tuning；pitched-only 音高不依赖它，只是格式占位，仅 warning。
    if (!tuning_placeholder_tracks.empty()) {
        std::string names;
        for (const std::string& id : tuning_placeholder_tracks) {
            if (!names.empty()) {
                names += ", ";
            }
            names += "'" + id + "'";
        }
        const std::string message =
            "非 TAB 轨缺少调弦（" + names +
            "），按默认 6 弦 [40,45,50,55,59,64] 占位写出（pitched-only 音高不依赖调弦）";
        out.warnings.push_back(message);
    }
    if (clef_unknown_count > 0) {
        const std::string message = "谱号未知 " + std::to_string(clef_unknown_count) +
                                    " 处，按 clef_transpose 缺省谱号写出";
        out.warnings.push_back(message);
    }
    if (slur_invalid_count > 0) {
        const std::string message =
            "slur 范围非法（from_beat/to_beat 越界或 to_beat <= from_beat），未写出（" +
            std::to_string(slur_invalid_count) + " 处）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"slur_invalid", message});
    }
    if (slur_unrepresented_count > 0) {
        const std::string message =
            "连音线（slur）端点 voice 不同（GPIF Legato 只能同 voice），未写出（" +
            std::to_string(slur_unrepresented_count) + " 处）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"slur_unrepresented", message});
    }
    if (slur_overlap_groups > 0) {
        const std::string message =
            "连音线（slur）重叠：" + std::to_string(slur_overlap_groups) + " 处重叠（受影响 " +
            std::to_string(slur_overlap_spans) + " 条 slur）按布尔 OR 合并为 " +
            std::to_string(slur_overlap_groups) +
            " 条连续 Legato 链；GPIF Legato 每 voice 同时只能表示一条链，读回 slur 数会少于 "
            "canonical";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"slur_overlap_merged", message});
    }
    if (ghost_count > 0) {
        const std::string message =
            "幽灵音（ghost）未写出（" + std::to_string(ghost_count) + " 个，按普通音写出）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"ghost_unrepresented", message});
    }
    if (slide_count > 0) {
        const std::string message = "滑音（slide）未写出（" + std::to_string(slide_count) + " 个）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"slide_unrepresented", message});
    }
    if (dead_count > 0) {
        const std::string message =
            "闷音（dead）未写出（" + std::to_string(dead_count) + " 个，按普通音写出）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"dead_note_unrepresented", message});
    }
    if (tie_unmatched_count > 0) {
        const std::string message = "tie 延续音找不到紧邻前一拍的同音高起点，未写出 tie（" +
                                    std::to_string(tie_unmatched_count) + " 个）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"tie_unmatched", message});
    }
    int barline_count = 0;
    int repeat_count = 0;
    for (const assemble::Measure& measure : document.measures) {
        if (measure.barline != assemble::BarlineStyle::kSingle) {
            ++barline_count;
        }
        if (measure.repeat_open || measure.repeat_close != -1 || measure.repeat_alternative != 0) {
            ++repeat_count;
        }
    }
    if (barline_count > 0) {
        const std::string message =
            "小节线样式未写出（" + std::to_string(barline_count) + " 处非单小节线）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"barline_unrepresented", message});
    }
    if (repeat_count > 0) {
        const std::string message =
            "反复记号未写出（" + std::to_string(repeat_count) + " 处 repeat/ending）";
        out.warnings.push_back(message);
        out.lossy_reasons.push_back(assemble::LossyReason{"repeat_unrepresented", message});
    }
    return out;
}

} // namespace aiaomr::writers::detail
