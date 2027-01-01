#include "validate.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/pitch.hpp"
#include "../ticks.hpp"

namespace aiaomr::assemble::detail {
namespace {

using detail::duration_ticks;
using detail::measure_ticks;
using detail::valid_duration;

bool valid_clef(skeleton::Clef clef) {
    switch (clef) {
    case skeleton::Clef::kBass:
    case skeleton::Clef::kTreble:
    case skeleton::Clef::kUnknown:
        return true;
    }
    return false;
}

std::string scope_prefix(const Track& track, int staff, bool target_messages) {
    if (target_messages) {
        return {};
    }
    return "track '" + track.header.id + "' staff " + std::to_string(staff) + ": ";
}

// 每个 track/staff 的跨小节 tie/slide 状态（与旧 validate 的 per-string 状态机同义）。
// TAB 音按弦号（1..7，TAB 弦号口径）；staff-only 音按写谱 MIDI 音高。
struct ScopeState {
    std::map<int, int> last_fret;  // tab: string -> fret
    std::map<int, int> last_pitch; // staff-only: written midi -> written midi
    std::set<int> slide_pending_tab;
    std::set<int> slide_pending_pitch;
};

struct Scope {
    const Track* track{nullptr};
    int staff_index{0};
    bool diagnostics{false};
    std::string prefix;
    ScopeState state;
    ScopeState voice1_state; // staff 同谱表第二声部的跨小节 tie/slide 状态
    ScopeState voice2_state; // 第三声部（GP7 投影支持 voice 0..3）
    ScopeState voice3_state; // 第四声部
};

using DiagnosticsState = ValidationLossyCounts;

struct EffectiveStaff {
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    std::optional<KeySignature> key;
};

EffectiveStaff effective_staff(const Staff& staff, int display_index) {
    EffectiveStaff effective;
    effective.clef = staff.clef;
    effective.key = staff.key;
    for (const skeleton::ClefChange& change : staff.clef_changes) {
        if (change.measure > 0 && change.measure <= display_index) {
            effective.clef = change.clef;
        }
    }
    for (const KeyChange& change : staff.key_changes) {
        if (change.measure > 0 && change.measure <= display_index) {
            if (change.fifths.has_value()) {
                effective.key = KeySignature{*change.fifths, change.major};
            } else {
                effective.key.reset();
            }
        }
    }
    return effective;
}

// 共享物理小节序列（index/source/time）；key/clef 是 per-staff，不在这里。
void validate_shared_measures(const ScoreDocument& document, std::vector<std::string>& errors) {
    if (document.measures.empty()) {
        errors.push_back("measures 为空");
        return;
    }
    if (document.measures.size() > 10000U) {
        errors.push_back("measures 超过 10000，疑似装配错误");
    }
    bool source_index_known = false;
    int previous_source_index = 0;
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const Measure& measure = document.measures[index];
        const int number = static_cast<int>(index) + 1;
        if (measure.index != number) {
            errors.push_back("measure " + std::to_string(number) + ": index 应为 " +
                             std::to_string(number) + "（实际 " + std::to_string(measure.index) +
                             "），小节顺序不可信");
        }
        if (measure.source_index != 0) {
            source_index_known = true;
            if (measure.source_index < previous_source_index) {
                errors.push_back("measure " + std::to_string(number) + ": source_index " +
                                 std::to_string(measure.source_index) + " 小于前一个 " +
                                 std::to_string(previous_source_index) + "，显示格顺序不可信");
            }
            previous_source_index = measure.source_index;
        } else if (source_index_known) {
            errors.push_back("measure " + std::to_string(number) +
                             ": source_index=0 出现在已知来源之后，顺序不可信");
        }
        if (measure.time_beats < 1 || measure.time_beats > 32) {
            errors.push_back("measure " + std::to_string(number) + ": time_beats 越界");
        }
        switch (measure.time_beat_type) {
        case 1:
        case 2:
        case 4:
        case 8:
        case 16:
        case 32:
        case 64:
            break;
        default:
            errors.push_back("measure " + std::to_string(number) + ": time_beat_type 非法");
            break;
        }
    }
}

bool same_pitch(const std::optional<common::Pitch>& left,
                const std::optional<common::Pitch>& right) {
    return left.has_value() == right.has_value() && (!left.has_value() || *left == *right);
}

bool same_tab(const std::optional<common::TabPosition>& left,
              const std::optional<common::TabPosition>& right) {
    return left.has_value() == right.has_value() && (!left.has_value() || *left == *right);
}

bool same_note(const Note& left, const Note& right) {
    return left.string == right.string && left.fret == right.fret && left.kind == right.kind &&
           left.ghost == right.ghost && left.slides == right.slides && left.staff == right.staff &&
           same_pitch(left.written_pitch, right.written_pitch) && same_tab(left.tab, right.tab);
}

bool same_beat(const Beat& left, const Beat& right) {
    if (left.duration != right.duration || left.dotted != right.dotted || left.kind != right.kind ||
        left.text != right.text || left.voice != right.voice ||
        left.notes.size() != right.notes.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.notes.size(); ++index) {
        if (!same_note(left.notes[index], right.notes[index])) {
            return false;
        }
    }
    return true;
}

bool same_slurs(const std::vector<SlurSpan>& left, const std::vector<SlurSpan>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (left[index].from_beat != right[index].from_beat ||
            left[index].to_beat != right[index].to_beat || left[index].kind != right[index].kind) {
            return false;
        }
    }
    return true;
}

// 旧 writer/测试只读 header/measures 的 legacy 目标投影。tracks 非空时，若投影被填充
// （header.string_count 或旧目标内容非默认），必须与 target track 的 target staff 一致；
// 完全未填充（canonical-only 内存文档）跳过。
bool legacy_projection_populated(const ScoreDocument& document) {
    if (document.header.string_count != 0 || !document.header.tuning.empty()) {
        return true;
    }
    for (const Measure& measure : document.measures) {
        if (!measure.beats.empty() || measure.clef != skeleton::Clef::kUnknown ||
            measure.key_fifths != 0 || !measure.key_major || !measure.slurs.empty()) {
            return true;
        }
    }
    return false;
}

void validate_projection(const ScoreDocument& document, std::vector<std::string>& errors) {
    if (!legacy_projection_populated(document) || !document.target.has_value()) {
        return;
    }
    const Track* target_track = nullptr;
    for (const Track& track : document.tracks) {
        if (track.header.id == document.target->track) {
            target_track = &track;
            break;
        }
    }
    if (target_track == nullptr || document.target->staff < 0 ||
        document.target->staff >= static_cast<int>(target_track->staves.size())) {
        return;
    }
    const int staff_index = document.target->staff;
    const ScoreHeader& legacy = document.header;
    const TrackHeader& header = target_track->header;
    if (legacy.string_count != header.string_count) {
        errors.push_back(
            "target projection: header.string_count=" + std::to_string(legacy.string_count) +
            " != target track " + std::to_string(header.string_count));
    }
    if (legacy.tuning != header.tuning) {
        errors.push_back("target projection: header.tuning 与 target track 不一致");
    }
    if (legacy.fret_count != header.fret_count) {
        errors.push_back("target projection: header.fret_count 与 target track 不一致");
    }
    if (legacy.clef_transpose != header.clef_transpose) {
        errors.push_back("target projection: header.clef_transpose 与 target track 不一致");
    }
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const std::string number = std::to_string(index + 1);
        const Measure& projected = document.measures[index];
        if (index >= target_track->measures.size() ||
            staff_index >= static_cast<int>(target_track->measures[index].staves.size())) {
            continue;
        }
        const StaffMeasure& canonical = target_track->measures[index].staves[staff_index];
        if (projected.clef != canonical.clef) {
            errors.push_back("target projection: measure " + number +
                             " clef 与 target staff 不一致");
        }
        if (canonical.key.has_value() && (projected.key_fifths != canonical.key->fifths ||
                                          projected.key_major != canonical.key->major)) {
            errors.push_back("target projection: measure " + number +
                             " key 与 target staff 不一致");
        }
        if (!same_slurs(projected.slurs, canonical.slurs)) {
            errors.push_back("target projection: measure " + number +
                             " slurs 与 target staff 不一致");
        }
        if (projected.beats.size() != canonical.beats.size()) {
            errors.push_back("target projection: measure " + number +
                             " beats 与 target staff 不一致");
        } else {
            for (std::size_t beat = 0; beat < projected.beats.size(); ++beat) {
                if (!same_beat(projected.beats[beat], canonical.beats[beat])) {
                    errors.push_back("target projection: measure " + number +
                                     " beats 与 target "
                                     "staff 不一致");
                    break;
                }
            }
        }
    }
}

void validate_track_structures(const ScoreDocument& document, int target_track_index,
                               std::vector<std::string>& errors) {
    std::set<common::TrackId> ids;
    for (std::size_t track_index = 0; track_index < document.tracks.size(); ++track_index) {
        const Track& track = document.tracks[track_index];
        const TrackHeader& header = track.header;
        const std::string tid = header.id.empty() ? ("#" + std::to_string(track_index)) : header.id;
        const std::string where = "track '" + tid + "': ";
        if (header.id.empty()) {
            errors.push_back("track " + std::to_string(track_index) + ": id 为空");
        } else if (!ids.insert(header.id).second) {
            errors.push_back("track '" + tid + "': TrackId 重复");
        }
        if (header.instrument == common::Instrument::kUnknown ||
            !common::instrument_is_pitched(header.instrument)) {
            errors.push_back(where + "instrument '" +
                             std::string(common::instrument_name(header.instrument)) +
                             "' 不可作为可写轨（需有音高）");
        }
        if (header.string_count < 0) {
            errors.push_back(where + "string_count 为负");
        } else if (header.string_count == 0) {
            if (!header.tuning.empty()) {
                errors.push_back(where + "string_count=0 但 tuning 非空");
            }
        } else if (header.tuning.size() != static_cast<std::size_t>(header.string_count)) {
            errors.push_back(where + "tuning 长度与 string_count 不一致");
        }
        if (header.fret_count < 0) {
            errors.push_back(where + "fret_count 为负");
        }
        if (track.staves.empty()) {
            errors.push_back(where + "staves 为空");
        }
        for (std::size_t staff_index = 0; staff_index < track.staves.size(); ++staff_index) {
            const Staff& staff = track.staves[staff_index];
            const std::string staff_where = where + "staff " + std::to_string(staff_index) + ": ";
            if (staff.index != static_cast<int>(staff_index)) {
                errors.push_back(staff_where + "index 应为 " + std::to_string(staff_index) +
                                 "（实际 " + std::to_string(staff.index) + "）");
            }
            if (!valid_clef(staff.clef)) {
                errors.push_back(staff_where + "未知初始 clef");
            }
            if (staff.key.has_value() && (staff.key->fifths < -7 || staff.key->fifths > 7)) {
                errors.push_back(staff_where + "初始 key fifths 越界");
            }
            int previous_measure = 0;
            for (const skeleton::ClefChange& change : staff.clef_changes) {
                if (change.measure < 1 || change.measure <= previous_measure) {
                    errors.push_back(staff_where + "clef_changes 的 measure 必须从 1 起严格递增");
                    break;
                }
                previous_measure = change.measure;
            }
            previous_measure = 0;
            for (const KeyChange& change : staff.key_changes) {
                if (change.measure < 1 || change.measure <= previous_measure) {
                    errors.push_back(staff_where + "key_changes 的 measure 必须从 1 起严格递增");
                    break;
                }
                previous_measure = change.measure;
                if (change.fifths.has_value() && (*change.fifths < -7 || *change.fifths > 7)) {
                    errors.push_back(staff_where + "key_changes fifths 越界");
                }
            }
        }
        if (track.measures.size() != document.measures.size()) {
            errors.push_back(where + "measures 数量 " + std::to_string(track.measures.size()) +
                             " != 共享小节数 " + std::to_string(document.measures.size()));
        }
        int present_count = 0;
        for (std::size_t measure_index = 0; measure_index < track.measures.size();
             ++measure_index) {
            const TrackMeasure& measure = track.measures[measure_index];
            const std::string number = std::to_string(measure_index + 1);
            if (measure.measure_index != static_cast<int>(measure_index) + 1) {
                errors.push_back(where + "measure_index 应为 " + number + "（实际 " +
                                 std::to_string(measure.measure_index) + "）");
            }
            if (!measure.present) {
                if (!measure.staves.empty()) {
                    errors.push_back(where + "measure " + number +
                                     ": present=false 但 staves 非空");
                }
                if (static_cast<int>(track_index) == target_track_index) {
                    errors.push_back(where + "measure " + number + ": target track 缺席");
                }
                continue;
            }
            ++present_count;
            if (measure.staves.size() != track.staves.size()) {
                errors.push_back(where + "measure " + number + ": present 小节的 staves 数量 " +
                                 std::to_string(measure.staves.size()) +
                                 " != " + std::to_string(track.staves.size()));
            }
            if (measure_index >= document.measures.size()) {
                continue;
            }
            const int source_index = document.measures[measure_index].source_index;
            const int display_index =
                source_index > 0 ? source_index : static_cast<int>(measure_index) + 1;
            for (std::size_t staff_index = 0;
                 staff_index < track.staves.size() && staff_index < measure.staves.size();
                 ++staff_index) {
                const EffectiveStaff expected =
                    effective_staff(track.staves[staff_index], display_index);
                const StaffMeasure& content = measure.staves[staff_index];
                const std::string staff_where =
                    where + "staff " + std::to_string(staff_index) + ": measure " + number + ": ";
                if (content.clef != expected.clef) {
                    errors.push_back(staff_where + "clef 与 Staff 初始/变化不一致");
                }
                const bool same_key = content.key.has_value() == expected.key.has_value() &&
                                      (!content.key.has_value() || *content.key == *expected.key);
                if (!same_key) {
                    errors.push_back(staff_where + "key 与 Staff 初始/变化不一致");
                }
            }
        }
        if (present_count == 0) {
            errors.push_back(where + "没有任何 present 小节");
        }
        if (static_cast<int>(track_index) == target_track_index &&
            !common::instrument_is_pitched(header.instrument)) {
            errors.push_back(where + "target track 必须是可写 pitched 乐器（实际 " +
                             std::string(common::instrument_name(header.instrument)) + "）");
        }
    }
}

void clear_tie_state(ScopeState& state) {
    state.last_fret.clear();
    state.last_pitch.clear();
}

void report_slide_pending_break(Scope& scope, const std::string& reason,
                                std::vector<std::string>& errors) {
    for (std::size_t index = 0; index < scope.state.slide_pending_tab.size(); ++index) {
        errors.push_back(scope.prefix + "slideTo 之后缺同弦后继音（" + reason + "）");
    }
    for (std::size_t index = 0; index < scope.state.slide_pending_pitch.size(); ++index) {
        errors.push_back(scope.prefix + "slideTo 之后缺同音高后继音（" + reason + "）");
    }
    scope.state.slide_pending_tab.clear();
    scope.state.slide_pending_pitch.clear();
}

void note_range_check(const Note& note, const std::string& where, const TrackHeader& header,
                      bool has_tab, std::vector<std::string>& errors) {
    if (!has_tab) {
        return;
    }
    const common::TabPosition tab = *note.tab;
    if (tab.string < 1 || tab.string > header.string_count) {
        errors.push_back(where + ": 弦号 " + std::to_string(tab.string) + " 越界");
    }
    if (tab.fret < 0 || tab.fret > header.fret_count) {
        errors.push_back(where + ": 品位 " + std::to_string(tab.fret) + " 越界");
    }
}

void validate_note(const Note& note, const std::string& where, const TrackHeader& header,
                   int staff_index, Scope& scope, std::vector<std::string>& errors) {
    const bool has_tab = note.tab.has_value();
    if (note.staff != staff_index) {
        errors.push_back(where + ": note.staff=" + std::to_string(note.staff) + " 与所在 staff " +
                         std::to_string(staff_index) + " 不一致");
    }
    if (!note.written_pitch.has_value()) {
        errors.push_back(where + ": canonical note 缺 written_pitch");
    } else if (!common::pitch_valid(*note.written_pitch)) {
        errors.push_back(where +
                         ": written_pitch midi=" + std::to_string(note.written_pitch->midi) +
                         " 与 step/alter/octave 不一致或越界");
    }
    if (header.string_count > 0 && !has_tab) {
        errors.push_back(where + ": 有 TAB 网格的轨 note 缺 tab");
    }
    if (header.string_count == 0 && has_tab) {
        errors.push_back(where + ": staff-only 轨 note 不应带 tab");
    }
    if (has_tab) {
        if (note.string != note.tab->string || note.fret != note.tab->fret) {
            errors.push_back(where + ": note.string/fret 与 tab 不一致");
        }
        if (note.written_pitch.has_value() && common::pitch_valid(*note.written_pitch) &&
            header.string_count > 0 && note.tab->string >= 1 &&
            note.tab->string <= static_cast<int>(header.tuning.size())) {
            const int sounding =
                header.tuning[static_cast<std::size_t>(note.tab->string - 1)] + note.tab->fret;
            const int expected = note.written_pitch->midi + header.transpose_semitones;
            if (sounding != expected) {
                errors.push_back(where + ": tab 发声音高 " + std::to_string(sounding) +
                                 " != written_midi+transpose " + std::to_string(expected));
            }
        }
    } else if (note.string != 0 || note.fret != 0) {
        errors.push_back(where + ": 无 tab 的 note 必须 string=fret=0");
    }
    if (note.written_pitch.has_value() && common::pitch_valid(*note.written_pitch) && !has_tab) {
        const int sounding = note.written_pitch->midi + header.transpose_semitones;
        if (sounding < 0 || sounding > 127) {
            errors.push_back(where + ": 发声音高 " + std::to_string(sounding) + " 越界");
        }
    }
    note_range_check(note, where, header, has_tab, errors);

    // TAB 音：旧 per-string 状态机（string 1..7 口径不变）；staff-only：按写谱 MIDI 音高。
    if (has_tab) {
        const int string = note.tab->string;
        const int fret = note.tab->fret;
        // D5：按 string_count 动态覆盖全部弦（不再硬编码 1..7；与 GP7 投影按 tuning.size() 一致）。
        const bool tracked = string >= 1 && string <= header.string_count;
        if (tracked) {
            if (scope.state.slide_pending_tab.count(string) != 0) {
                if (note.kind == NoteKind::kDead) {
                    errors.push_back(where + ": slideTo 的同弦后继音是死音，无法作为滑音终点");
                }
                scope.state.slide_pending_tab.erase(string);
            }
            for (const SlideKind slide : note.slides) {
                if (slide == SlideKind::kShiftSlideTo || slide == SlideKind::kLegatoSlideTo) {
                    scope.state.slide_pending_tab.insert(string);
                }
            }
        }
        // 同拍同弦重复：由 validate_beat 的 seen 集合单独检查（保持旧错误顺序）。
        if (note.kind == NoteKind::kTie) {
            if (note.ghost) {
                errors.push_back(where + ": tie 不能同时是 ghost");
            }
            if (!note.slides.empty()) {
                errors.push_back(where + ": tie 不能带滑音");
            }
            const auto previous =
                tracked ? scope.state.last_fret.find(string) : scope.state.last_fret.end();
            if (previous == scope.state.last_fret.end()) {
                errors.push_back(where + ": tie 找不到同弦前一个音");
            } else if (previous->second != fret) {
                errors.push_back(where + ": tie 的品与前一个音不一致");
            }
        }
        return;
    }
    if (!note.written_pitch.has_value() || !common::pitch_valid(*note.written_pitch)) {
        return;
    }
    const int pitch = note.written_pitch->midi;
    if (scope.state.slide_pending_pitch.count(pitch) != 0) {
        if (note.kind == NoteKind::kDead) {
            errors.push_back(where + ": slideTo 的同音高后继音是死音，无法作为滑音终点");
        }
        scope.state.slide_pending_pitch.erase(pitch);
    }
    for (const SlideKind slide : note.slides) {
        if (slide == SlideKind::kShiftSlideTo || slide == SlideKind::kLegatoSlideTo) {
            scope.state.slide_pending_pitch.insert(pitch);
        }
    }
    if (note.kind == NoteKind::kTie) {
        if (note.ghost) {
            errors.push_back(where + ": tie 不能同时是 ghost");
        }
        if (!note.slides.empty()) {
            errors.push_back(where + ": tie 不能带滑音");
        }
        if (scope.state.last_pitch.count(pitch) == 0) {
            errors.push_back(where + ": tie 找不到同音高前一个音");
        }
    }
}

// 单拍校验：与旧 validate_beat 同序；canonical 追加 pitch/tab/staff 校验。
int validate_beat(const Beat& beat, const std::string& where, const TrackHeader& header,
                  int staff_index, Scope& scope, DiagnosticsState& diagnostics,
                  std::vector<std::string>& errors, std::vector<std::string>& warnings) {
    if (!valid_duration(beat.duration)) {
        errors.push_back(where + ": 不认识的时值");
        return 0;
    }
    const int ticks = duration_ticks(beat.duration, beat.dotted);
    if (beat.kind == BeatKind::kRest) {
        if (!beat.notes.empty()) {
            errors.push_back(where + ": rest beat 不应带音符");
        }
        clear_tie_state(scope.state);
        report_slide_pending_break(scope, "被休止打断", errors);
        return ticks;
    }
    if (beat.kind == BeatKind::kEmpty) {
        if (scope.diagnostics) {
            ++diagnostics.incomplete_beats;
        }
        if (!beat.notes.empty()) {
            errors.push_back(where + ": empty beat 不应带音符");
        }
        if (scope.diagnostics) {
            if (beat.text.empty()) {
                warnings.push_back(where + ": 空占位 beat 没有 text 标记");
            } else {
                warnings.push_back(where + ": 空占位 beat（" + beat.text + "）");
            }
        }
        clear_tie_state(scope.state);
        report_slide_pending_break(scope, "被空拍打断", errors);
        return ticks;
    }
    if (beat.notes.empty()) {
        errors.push_back(where + ": normal beat 没有音符");
    }
    if (!beat.text.empty() && scope.diagnostics) {
        warnings.push_back(where + ": beat text 标记（" + beat.text + "）");
    }
    // 旧状态机：next 只含本拍发声的音（每拍重建），因此 tie 只能接紧邻前一拍。
    std::map<int, int> next_fret;
    std::map<int, int> next_pitch;
    std::set<int> seen_strings;
    std::set<int> seen_pitches;
    for (const Note& note : beat.notes) {
        const bool has_tab = note.tab.has_value();
        if (has_tab && note.tab->string >= 1 && note.tab->string <= header.string_count) {
            const int string = note.tab->string;
            if (!seen_strings.insert(string).second) {
                errors.push_back(where + ": 同拍同弦重复（目标格式不允许）");
            }
        }
        if (!has_tab && note.written_pitch.has_value() &&
            common::pitch_valid(*note.written_pitch)) {
            if (!seen_pitches.insert(note.written_pitch->midi).second) {
                errors.push_back(where + ": 同拍同音高重复");
            }
        }
        validate_note(note, where, header, staff_index, scope, errors);
        if (has_tab) {
            const int string = note.tab->string;
            if (string >= 1 && string <= header.string_count) {
                if (note.kind == NoteKind::kTie) {
                    const auto previous = scope.state.last_fret.find(string);
                    if (previous != scope.state.last_fret.end() &&
                        previous->second == note.tab->fret) {
                        next_fret[string] = note.tab->fret;
                    }
                } else if (note.kind == NoteKind::kNormal) {
                    next_fret[string] = note.tab->fret;
                }
            }
        } else if (note.written_pitch.has_value() && common::pitch_valid(*note.written_pitch)) {
            const int pitch = note.written_pitch->midi;
            if (note.kind == NoteKind::kTie) {
                if (scope.state.last_pitch.count(pitch) != 0) {
                    next_pitch[pitch] = pitch;
                }
            } else if (note.kind == NoteKind::kNormal) {
                next_pitch[pitch] = pitch;
            }
        }
    }
    scope.state.last_fret = std::move(next_fret);
    scope.state.last_pitch = std::move(next_pitch);
    return ticks;
}

void validate_staff_measure(const ScoreDocument& document, Scope& scope, std::size_t measure_index,
                            DiagnosticsState& diagnostics, std::vector<std::string>& errors,
                            std::vector<std::string>& warnings) {
    const Measure& shared = document.measures[measure_index];
    const TrackMeasure& track_measure = scope.track->measures[measure_index];
    if (!track_measure.present ||
        scope.staff_index >= static_cast<int>(track_measure.staves.size())) {
        return;
    }
    const StaffMeasure& content = track_measure.staves[static_cast<std::size_t>(scope.staff_index)];
    const int number = static_cast<int>(measure_index) + 1;
    const std::string measure_where = scope.prefix + "measure " + std::to_string(number);
    if (content.key.has_value() && (content.key->fifths < -7 || content.key->fifths > 7)) {
        errors.push_back(measure_where + ": key_fifths 越界");
    }
    for (const SlurSpan& slur : content.slurs) {
        if (slur.from_beat < 0 || slur.to_beat <= slur.from_beat ||
            slur.to_beat >= static_cast<int>(content.beats.size())) {
            errors.push_back(measure_where +
                             ": slur 范围非法（from_beat=" + std::to_string(slur.from_beat) +
                             ", to_beat=" + std::to_string(slur.to_beat) +
                             "，beats=" + std::to_string(content.beats.size()) + "）");
        }
    }
    if (content.beats.empty()) {
        if (scope.diagnostics) {
            ++diagnostics.empty_measures;
            warnings.push_back(measure_where + ": 没有 beat（空小节）");
        }
    }
    const int bar_ticks = measure_ticks(shared.time_beats, shared.time_beat_type);
    bool has_second_voice = false;
    for (const Beat& beat : content.beats) {
        has_second_voice = has_second_voice || beat.voice != 0;
    }
    if (!has_second_voice) {
        int total_ticks = 0;
        for (std::size_t beat_index = 0; beat_index < content.beats.size(); ++beat_index) {
            const std::string where = measure_where + " beat " + std::to_string(beat_index + 1);
            total_ticks += validate_beat(content.beats[beat_index], where, scope.track->header,
                                         scope.staff_index, scope, diagnostics, errors, warnings);
        }
        if (!content.beats.empty() && total_ticks != bar_ticks) {
            if (scope.diagnostics) {
                ++diagnostics.duration_mismatch_measures;
                if (total_ticks < bar_ticks) {
                    ++diagnostics.duration_gap_measures;
                } else {
                    ++diagnostics.duration_overflow_measures;
                }
                warnings.push_back(measure_where + ": 时值合计 " + std::to_string(total_ticks) +
                                   " != " + std::to_string(bar_ticks));
            }
        }
    } else {
        // 同 staff 多声部：tie/slide 状态与 tick 合计都按 voice 分开，不把同时发生的声部先后
        // 相加。各 voice 的跨小节状态存在 scope.state / voice1..3_state（voice>3 不在 GP7
        // 投影范围内，这里也不校验）。
        ScopeState voice_state[4] = {scope.state, scope.voice1_state, scope.voice2_state,
                                     scope.voice3_state};
        int voice_ticks[4] = {0, 0, 0, 0};
        bool voice_present[4] = {false, false, false, false};
        for (int voice = 0; voice < 4; ++voice) {
            scope.state = voice_state[voice];
            for (std::size_t beat_index = 0; beat_index < content.beats.size(); ++beat_index) {
                const Beat& beat = content.beats[beat_index];
                if (beat.voice != voice) {
                    continue;
                }
                voice_present[voice] = true;
                const std::string where = measure_where + " beat " + std::to_string(beat_index + 1);
                voice_ticks[voice] +=
                    validate_beat(beat, where, scope.track->header, scope.staff_index, scope,
                                  diagnostics, errors, warnings);
            }
            voice_state[voice] = scope.state;
        }
        scope.state = voice_state[0];
        scope.voice1_state = voice_state[1];
        scope.voice2_state = voice_state[2];
        scope.voice3_state = voice_state[3];
        bool any_mismatch = false;
        bool any_gap = false;
        bool any_overflow = false;
        for (int voice = 0; voice < 4; ++voice) {
            if (voice_present[voice] && voice_ticks[voice] != bar_ticks && scope.diagnostics) {
                any_mismatch = true;
                if (voice_ticks[voice] < bar_ticks) {
                    any_gap = true;
                } else {
                    any_overflow = true;
                }
                warnings.push_back(measure_where + ": voice " + std::to_string(voice) +
                                   " 时值合计 " + std::to_string(voice_ticks[voice]) +
                                   " != " + std::to_string(bar_ticks));
            }
        }
        if (any_mismatch) {
            ++diagnostics.duration_mismatch_measures;
        }
        if (any_gap) {
            ++diagnostics.duration_gap_measures;
        }
        if (any_overflow) {
            ++diagnostics.duration_overflow_measures;
        }
    }
}

} // namespace

void validate_system_breaks(const ScoreDocument& document, std::vector<std::string>& errors) {
    const std::vector<int>& breaks = document.system_break_after;
    if (breaks.empty()) {
        return;
    }
    if (document.measures.empty()) {
        errors.push_back("system_break_after: measures 为空");
        return;
    }
    // 显示格 -> 最后一个物理小节号；多小节休止展开后同一显示格会重复复用 source_index。
    std::map<int, int> last_physical;
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const Measure& measure = document.measures[index];
        const int display =
            measure.source_index > 0 ? measure.source_index : static_cast<int>(index) + 1;
        last_physical[display] = static_cast<int>(index) + 1;
    }
    int previous = 0;
    for (const int boundary : breaks) {
        if (boundary <= previous) {
            errors.push_back("system_break_after: 必须严格升序（" + std::to_string(previous) +
                             " -> " + std::to_string(boundary) + "）");
            continue;
        }
        previous = boundary;
        const auto it = last_physical.find(boundary);
        if (it == last_physical.end()) {
            errors.push_back("system_break_after: 显示小节 " + std::to_string(boundary) +
                             " 不存在");
            continue;
        }
        if (it->second >= static_cast<int>(document.measures.size())) {
            errors.push_back("system_break_after: 不能断在末 system 之后（显示小节 " +
                             std::to_string(boundary) + "）");
        }
    }
}

void append_lossy_reasons(const ValidationLossyCounts& counts,
                          std::vector<LossyReason>& lossy_reasons) {
    if (counts.empty_measures > 0) {
        lossy_reasons.push_back(
            LossyReason{"empty_measure", std::to_string(counts.empty_measures) +
                                             " 个小节没有 beat（空小节），文件可打开但需人工补"});
    }
    if (counts.incomplete_beats > 0) {
        lossy_reasons.push_back(
            LossyReason{"incomplete_beat", std::to_string(counts.incomplete_beats) +
                                               " 个 beat 未读出（kEmpty 占位），未猜音符/休止"});
    }
    if (counts.duration_mismatch_measures > 0) {
        lossy_reasons.push_back(
            LossyReason{"duration_sum_mismatch", std::to_string(counts.duration_mismatch_measures) +
                                                     " 个小节的时值合计与拍号不符"});
    }
    if (counts.duration_gap_measures > 0) {
        lossy_reasons.push_back(
            LossyReason{"duration_gap", std::to_string(counts.duration_gap_measures) +
                                            " 个小节的 beat 合计少于拍号，末尾缺时值（未补猜）"});
    }
    if (counts.duration_overflow_measures > 0) {
        lossy_reasons.push_back(LossyReason{
            "duration_overflow", std::to_string(counts.duration_overflow_measures) +
                                     " 个小节的 beat 合计超过拍号（未截断，优先查检测重复）"});
    }
}

ScoreValidation validate_track_document(const ScoreDocument& document,
                                        std::span<const common::TrackId> write_tracks) {
    ScoreValidation result;
    DiagnosticsState diagnostics;

    // 0) target 解析（错误已在此报告；结构校验继续尽可能收集）。
    int target_track_index = -1;
    int target_staff_index = -1;
    if (!document.target.has_value()) {
        result.errors.push_back("canonical: target 缺失");
    } else {
        for (std::size_t index = 0; index < document.tracks.size(); ++index) {
            if (document.tracks[index].header.id == document.target->track) {
                target_track_index = static_cast<int>(index);
                break;
            }
        }
        if (target_track_index < 0) {
            result.errors.push_back("target track '" + document.target->track + "' 不存在");
        } else {
            const int staff_count = static_cast<int>(
                document.tracks[static_cast<std::size_t>(target_track_index)].staves.size());
            if (document.target->staff < 0 || document.target->staff >= staff_count) {
                result.errors.push_back("target staff " + std::to_string(document.target->staff) +
                                        " 越界（track '" + document.target->track + "' 有 " +
                                        std::to_string(staff_count) + " 个 staff）");
            } else {
                target_staff_index = document.target->staff;
            }
        }
    }

    validate_shared_measures(document, result.errors);
    validate_system_breaks(document, result.errors);
    validate_track_structures(document, target_track_index, result.errors);
    validate_projection(document, result.errors);

    // 1) scopes：每 (track, staff) 一份；选择集决定 warnings/lossy/incomplete 统计。
    std::vector<Scope> scopes;
    std::vector<std::vector<int>> scope_of(document.tracks.size());
    for (std::size_t track_index = 0; track_index < document.tracks.size(); ++track_index) {
        const Track& track = document.tracks[track_index];
        scope_of[track_index].resize(track.staves.size(), -1);
        for (std::size_t staff_index = 0; staff_index < track.staves.size(); ++staff_index) {
            Scope scope;
            scope.track = &track;
            scope.staff_index = static_cast<int>(staff_index);
            scope.diagnostics = false;
            scope.prefix = scope_prefix(track, static_cast<int>(staff_index), false);
            scope_of[track_index][staff_index] = static_cast<int>(scopes.size());
            scopes.push_back(std::move(scope));
        }
    }
    std::vector<int> selected;
    if (write_tracks.empty()) {
        // 默认写出整条目标轨（writers::resolve_write_tracks），诊断范围必须与之一致：目标 staff
        // 保持无 prefix 的旧文案与顺序，同轨其它 staff 带 prefix 计入 warnings/lossy/incomplete，
        // 否则第二 staff 的空拍/占位会被静默写出（strict 也拦不住）。
        if (target_track_index >= 0) {
            const std::vector<int>& track_scopes =
                scope_of[static_cast<std::size_t>(target_track_index)];
            if (target_staff_index >= 0 &&
                static_cast<std::size_t>(target_staff_index) < track_scopes.size()) {
                const int scope_index = track_scopes[static_cast<std::size_t>(target_staff_index)];
                if (scope_index >= 0) {
                    scopes[static_cast<std::size_t>(scope_index)].diagnostics = true;
                    scopes[static_cast<std::size_t>(scope_index)].prefix.clear();
                    selected.push_back(scope_index);
                }
            }
            for (std::size_t staff_index = 0; staff_index < track_scopes.size(); ++staff_index) {
                if (static_cast<int>(staff_index) == target_staff_index) {
                    continue;
                }
                const int scope_index = track_scopes[staff_index];
                if (scope_index < 0) {
                    continue;
                }
                scopes[static_cast<std::size_t>(scope_index)].diagnostics = true;
                selected.push_back(scope_index);
            }
        }
    } else {
        std::set<common::TrackId> seen;
        for (const common::TrackId& id : write_tracks) {
            if (!seen.insert(id).second) {
                continue;
            }
            int track_index = -1;
            for (std::size_t index = 0; index < document.tracks.size(); ++index) {
                if (document.tracks[index].header.id == id) {
                    track_index = static_cast<int>(index);
                    break;
                }
            }
            if (track_index < 0) {
                result.errors.push_back("write_tracks: 未知 track '" + id + "'");
                continue;
            }
            for (const int scope_index : scope_of[static_cast<std::size_t>(track_index)]) {
                if (scope_index < 0) {
                    continue;
                }
                scopes[static_cast<std::size_t>(scope_index)].diagnostics = true;
                selected.push_back(scope_index);
            }
        }
    }

    // 2) 选中 scopes：物理小节为外层（旧目标单轨顺序不变）；未选中 scopes 只收集 errors。
    for (std::size_t measure_index = 0; measure_index < document.measures.size(); ++measure_index) {
        for (const int scope_index : selected) {
            validate_staff_measure(document, scopes[static_cast<std::size_t>(scope_index)],
                                   measure_index, diagnostics, result.errors, result.warnings);
        }
    }
    std::vector<bool> is_selected(scopes.size(), false);
    for (const int scope_index : selected) {
        is_selected[static_cast<std::size_t>(scope_index)] = true;
    }
    for (std::size_t scope_index = 0; scope_index < scopes.size(); ++scope_index) {
        if (is_selected[scope_index]) {
            continue;
        }
        for (std::size_t measure_index = 0; measure_index < document.measures.size();
             ++measure_index) {
            validate_staff_measure(document, scopes[scope_index], measure_index, diagnostics,
                                   result.errors, result.warnings);
        }
    }

    // 3) 文档结束仍有 slideTo pending。
    const auto report_pending = [&result](const Scope& scope) {
        const ScopeState* states[4] = {&scope.state, &scope.voice1_state, &scope.voice2_state,
                                       &scope.voice3_state};
        for (const ScopeState* state : states) {
            for (std::size_t index = 0; index < state->slide_pending_tab.size(); ++index) {
                result.errors.push_back(scope.prefix + "slideTo 之后缺同弦后继音（文档结束）");
            }
            for (std::size_t index = 0; index < state->slide_pending_pitch.size(); ++index) {
                result.errors.push_back(scope.prefix + "slideTo 之后缺同音高后继音（文档结束）");
            }
        }
    };
    for (const int scope_index : selected) {
        Scope& scope = scopes[static_cast<std::size_t>(scope_index)];
        report_pending(scope);
        scope.state.slide_pending_tab.clear();
        scope.state.slide_pending_pitch.clear();
        scope.voice1_state.slide_pending_tab.clear();
        scope.voice1_state.slide_pending_pitch.clear();
        scope.voice2_state.slide_pending_tab.clear();
        scope.voice2_state.slide_pending_pitch.clear();
        scope.voice3_state.slide_pending_tab.clear();
        scope.voice3_state.slide_pending_pitch.clear();
    }
    for (std::size_t scope_index = 0; scope_index < scopes.size(); ++scope_index) {
        if (is_selected[scope_index]) {
            continue;
        }
        report_pending(scopes[scope_index]);
    }

    result.incomplete_beats = diagnostics.incomplete_beats;
    append_lossy_reasons(diagnostics, result.lossy_reasons);
    return result;
}

} // namespace aiaomr::assemble::detail
