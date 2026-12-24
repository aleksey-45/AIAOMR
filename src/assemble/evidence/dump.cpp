#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::assemble {
namespace {

std::string_view duration_name(DurationValue value) {
    switch (value) {
    case DurationValue::kWhole:
        return "whole";
    case DurationValue::kHalf:
        return "half";
    case DurationValue::kQuarter:
        return "quarter";
    case DurationValue::kEighth:
        return "eighth";
    case DurationValue::kSixteenth:
        return "sixteenth";
    case DurationValue::kThirtySecond:
        return "thirty_second";
    case DurationValue::kSixtyFourth:
        return "sixty_fourth";
    }
    return "quarter";
}

std::string_view beat_kind_name(BeatKind kind) {
    switch (kind) {
    case BeatKind::kNormal:
        return "normal";
    case BeatKind::kRest:
        return "rest";
    case BeatKind::kEmpty:
        return "empty";
    }
    return "normal";
}

std::string_view barline_name(BarlineStyle style) {
    switch (style) {
    case BarlineStyle::kSingle:
        return "single";
    case BarlineStyle::kDouble:
        return "double";
    case BarlineStyle::kFinal:
        return "final";
    }
    return "single";
}

std::string_view note_kind_name(NoteKind kind) {
    switch (kind) {
    case NoteKind::kNormal:
        return "normal";
    case NoteKind::kTie:
        return "tie";
    case NoteKind::kDead:
        return "dead";
    }
    return "normal";
}

std::string_view slide_name(SlideKind slide) {
    switch (slide) {
    case SlideKind::kShiftSlideTo:
        return "shiftSlideTo";
    case SlideKind::kLegatoSlideTo:
        return "legatoSlideTo";
    case SlideKind::kOutDownwards:
        return "outDownwards";
    case SlideKind::kOutUpwards:
        return "outUpwards";
    case SlideKind::kIntoFromBelow:
        return "intoFromBelow";
    case SlideKind::kIntoFromAbove:
        return "intoFromAbove";
    }
    return "outUpwards";
}

std::string_view clef_name(skeleton::Clef clef) {
    switch (clef) {
    case skeleton::Clef::kBass:
        return "bass";
    case skeleton::Clef::kTreble:
        return "treble";
    case skeleton::Clef::kUnknown:
        return "unknown";
    }
    return "unknown";
}

std::string_view navigation_name(skeleton::NavigationKind kind) {
    switch (kind) {
    case skeleton::NavigationKind::kSegno:
        return "segno";
    case skeleton::NavigationKind::kCoda:
        return "coda";
    case skeleton::NavigationKind::kFine:
        return "fine";
    case skeleton::NavigationKind::kDc:
        return "dc";
    case skeleton::NavigationKind::kDs:
        return "ds";
    case skeleton::NavigationKind::kToCoda:
        return "to_coda";
    }
    return "segno";
}

std::string_view slur_kind_name(SlurKind kind) {
    switch (kind) {
    case SlurKind::kSlur:
        return "slur";
    case SlurKind::kHammerOn:
        return "hammerOn";
    case SlurKind::kPullOff:
        return "pullOff";
    }
    return "slur";
}

// ---- canonical v2 JSON（T18A） ----

common::Json key_json(const std::optional<KeySignature>& key) {
    if (!key.has_value()) {
        return nullptr; // null = unknown，不是 fifths=0
    }
    return common::Json{{"fifths", key->fifths}, {"major", key->major}};
}

common::Json pitch_json(const common::Pitch& pitch) {
    return common::Json{{"step", std::string(common::pitch_step_name(pitch.step))},
                        {"alter", pitch.alter},
                        {"octave", pitch.octave},
                        {"midi", pitch.midi}};
}

// 旧单轨 JSON 没有写谱音高：由 TAB 发声音高（tuning+fret）按 transpose 反推写谱 MIDI，
// 再按调号拼写；没有 TAB 位置时只作 to_json 的防御性兜底（validate 会报缺 pitch/tab）。
common::Pitch resolved_written_pitch(const Note& note, const TrackHeader& header, int key_fifths) {
    if (note.written_pitch.has_value()) {
        return *note.written_pitch;
    }
    const auto derive_from_tab =
        [&header, key_fifths](const common::TabPosition& tab) -> std::optional<common::Pitch> {
        if (tab.string < 1 || tab.string > static_cast<int>(header.tuning.size())) {
            return std::nullopt;
        }
        const int sounding = header.tuning[static_cast<std::size_t>(tab.string - 1)] + tab.fret;
        const int written = sounding - header.transpose_semitones;
        return common::pitch_from_midi(written, key_fifths);
    };
    if (note.tab.has_value()) {
        if (const auto pitch = derive_from_tab(*note.tab); pitch.has_value()) {
            return *pitch;
        }
    } else if (note.string >= 1) {
        if (const auto pitch = derive_from_tab(common::TabPosition{note.string, note.fret});
            pitch.has_value()) {
            return *pitch;
        }
    }
    return common::pitch_from_midi(60, key_fifths).value_or(common::Pitch{});
}

common::Json canonical_note_json(const Note& note, const TrackHeader& header, int key_fifths) {
    common::Json note_json;
    note_json["type"] = note_kind_name(note.kind);
    note_json["ghost"] = note.ghost;
    note_json["staff"] = note.staff;
    note_json["pitch"] = pitch_json(resolved_written_pitch(note, header, key_fifths));
    if (note.tab.has_value()) {
        note_json["tab"] = common::Json{{"string", note.tab->string}, {"fret", note.tab->fret}};
    } else if (header.string_count > 0 && note.string >= 1) {
        note_json["tab"] = common::Json{{"string", note.string}, {"fret", note.fret}};
    }
    if (!note.slides.empty()) {
        common::Json slides = common::Json::array();
        for (const SlideKind slide : note.slides) {
            slides.push_back(std::string(slide_name(slide)));
        }
        note_json["slides"] = std::move(slides);
    }
    return note_json;
}

common::Json canonical_beat_json(const Beat& beat, const TrackHeader& header, int key_fifths) {
    common::Json beat_json{{"duration", duration_name(beat.duration)},
                           {"dotted", beat.dotted},
                           {"kind", beat_kind_name(beat.kind)}};
    if (!beat.text.empty()) {
        beat_json["text"] = beat.text;
    }
    if (beat.voice != 0) {
        beat_json["voice"] = beat.voice;
    }
    common::Json notes = common::Json::array();
    for (const Note& note : beat.notes) {
        notes.push_back(canonical_note_json(note, header, key_fifths));
    }
    beat_json["notes"] = std::move(notes);
    return beat_json;
}

common::Json slurs_json(const std::vector<SlurSpan>& slurs) {
    common::Json array = common::Json::array();
    for (const SlurSpan& slur : slurs) {
        array.push_back(common::Json{{"from_beat", slur.from_beat},
                                     {"to_beat", slur.to_beat},
                                     {"kind", slur_kind_name(slur.kind)}});
    }
    return array;
}

common::Json clef_changes_json(const std::vector<skeleton::ClefChange>& changes) {
    common::Json array = common::Json::array();
    for (const skeleton::ClefChange& change : changes) {
        array.push_back(
            common::Json{{"measure", change.measure}, {"clef", clef_name(change.clef)}});
    }
    return array;
}

common::Json key_changes_json(const std::vector<KeyChange>& changes) {
    common::Json array = common::Json::array();
    for (const KeyChange& change : changes) {
        common::Json item{{"measure", change.measure}, {"major", change.major}};
        if (change.fifths.has_value()) {
            item["fifths"] = *change.fifths;
        }
        array.push_back(std::move(item));
    }
    return array;
}

common::Json staff_measure_json(const StaffMeasure& measure, const TrackHeader& header) {
    const int key_fifths = measure.key.has_value() ? measure.key->fifths : 0;
    common::Json beats = common::Json::array();
    for (const Beat& beat : measure.beats) {
        beats.push_back(canonical_beat_json(beat, header, key_fifths));
    }
    return common::Json{{"clef", clef_name(measure.clef)},
                        {"key", key_json(measure.key)},
                        {"beats", std::move(beats)},
                        {"slurs", slurs_json(measure.slurs)}};
}

common::Json track_json(const Track& track) {
    const TrackHeader& header = track.header;
    common::Json json{{"id", header.id},
                      {"name", header.name},
                      {"instrument", std::string(common::instrument_name(header.instrument))},
                      {"transpose_semitones", header.transpose_semitones},
                      {"string_count", header.string_count},
                      {"tuning", header.tuning},
                      {"fret_count", header.fret_count},
                      {"clef_transpose", header.clef_transpose}};
    if (header.program.has_value()) {
        json["program"] = *header.program;
    }
    common::Json staves = common::Json::array();
    for (const Staff& staff : track.staves) {
        staves.push_back(common::Json{{"index", staff.index},
                                      {"clef", clef_name(staff.clef)},
                                      {"key", key_json(staff.key)},
                                      {"clef_changes", clef_changes_json(staff.clef_changes)},
                                      {"key_changes", key_changes_json(staff.key_changes)}});
    }
    json["staves"] = std::move(staves);
    common::Json measures = common::Json::array();
    for (const TrackMeasure& measure : track.measures) {
        common::Json staves_json = common::Json::array();
        for (const StaffMeasure& content : measure.staves) {
            staves_json.push_back(staff_measure_json(content, header));
        }
        measures.push_back(common::Json{{"measure_index", measure.measure_index},
                                        {"present", measure.present},
                                        {"staves", std::move(staves_json)}});
    }
    json["measures"] = std::move(measures);
    return json;
}

common::Json to_json_v2(const ScoreDocument& document, const std::vector<Track>& tracks,
                        const std::optional<TargetRef>& target) {
    common::Json json;
    json["schema_version"] = 2;
    json["layer"] = "writers";
    const ScoreHeader& header = document.header;
    json["header"] = common::Json{{"title", header.title},
                                  {"artist", header.artist},
                                  {"tabber", header.tabber},
                                  {"tempo", header.tempo}};
    common::Json measures = common::Json::array();
    for (const Measure& measure : document.measures) {
        measures.push_back(
            common::Json{{"index", measure.index},
                         {"source_index", measure.source_index},
                         {"time", common::Json{{"beats", measure.time_beats},
                                               {"beat_type", measure.time_beat_type}}},
                         {"barline", barline_name(measure.barline)},
                         {"repeat_open", measure.repeat_open},
                         {"repeat_close", measure.repeat_close},
                         {"repeat_alternative", measure.repeat_alternative}});
    }
    json["measures"] = std::move(measures);
    if (target.has_value()) {
        json["target"] = common::Json{{"track", target->track}, {"staff", target->staff}};
    } else {
        json["target"] = nullptr;
    }
    common::Json tracks_json = common::Json::array();
    for (const Track& track : tracks) {
        tracks_json.push_back(track_json(track));
    }
    json["tracks"] = std::move(tracks_json);
    common::Json navigations = common::Json::array();
    for (const skeleton::NavigationMark& mark : document.navigations) {
        navigations.push_back(
            common::Json{{"measure", mark.measure}, {"kind", navigation_name(mark.kind)}});
    }
    json["navigations"] = std::move(navigations);
    return json;
}

// 旧单轨 ScoreDocument（tracks 为空）→ target-only Track 容器。目标 bass 的旧约定：
// id/name "bass"/"Bass"、transpose -12、staff 0；TAB 位置来自 string/fret；写谱音高由
// tuning+fret 与 transpose 反推，按每小节写谱调号拼写。
std::vector<Track> derive_tracks_from_legacy(const ScoreDocument& document, TargetRef& target) {
    Track track;
    track.header.id = "bass";
    track.header.name = "Bass";
    track.header.instrument = common::Instrument::kBass;
    track.header.transpose_semitones = -12;
    track.header.string_count = document.header.string_count;
    track.header.tuning = document.header.tuning;
    track.header.fret_count = document.header.fret_count;
    track.header.clef_transpose = document.header.clef_transpose;
    Staff staff;
    staff.index = 0;
    if (!document.measures.empty()) {
        const Measure& first = document.measures.front();
        staff.clef = first.clef;
        staff.key = KeySignature{first.key_fifths, first.key_major};
    }
    std::optional<KeySignature> previous_key = staff.key;
    skeleton::Clef previous_clef = staff.clef;
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const Measure& measure = document.measures[index];
        const int display =
            measure.source_index > 0 ? measure.source_index : static_cast<int>(index) + 1;
        if (index > 0) {
            const KeySignature key{measure.key_fifths, measure.key_major};
            if (!previous_key.has_value() || *previous_key != key) {
                staff.key_changes.push_back(KeyChange{display, key.fifths, key.major});
            }
            previous_key = key;
            if (measure.clef != previous_clef) {
                staff.clef_changes.push_back(skeleton::ClefChange{display, measure.clef});
                previous_clef = measure.clef;
            }
        }
        StaffMeasure content;
        content.clef = measure.clef;
        content.key = KeySignature{measure.key_fifths, measure.key_major};
        content.slurs = measure.slurs;
        content.beats = measure.beats;
        for (Beat& beat : content.beats) {
            for (Note& note : beat.notes) {
                note.staff = 0;
                if (note.string >= 1 &&
                    note.string <= static_cast<int>(track.header.tuning.size())) {
                    note.tab = common::TabPosition{note.string, note.fret};
                    const int sounding =
                        track.header.tuning[static_cast<std::size_t>(note.string - 1)] + note.fret;
                    const int written = sounding - track.header.transpose_semitones;
                    if (const auto pitch = common::pitch_from_midi(written, measure.key_fifths);
                        pitch.has_value()) {
                        note.written_pitch = *pitch;
                    }
                }
            }
        }
        TrackMeasure track_measure;
        track_measure.measure_index = static_cast<int>(index) + 1;
        track_measure.present = true;
        track_measure.staves.push_back(std::move(content));
        track.measures.push_back(std::move(track_measure));
    }
    track.staves.push_back(std::move(staff));
    target = TargetRef{"bass", 0};
    return std::vector<Track>{std::move(track)};
}

// 旧 v1 JSON 迁移：保留旧目标投影字段，并用 canonical 目标 staff 回填 Note 的
// tab/written_pitch（旧 writer 仍读 string/fret，不受影响）。
ScoreDocument migrate_legacy(ScoreDocument document) {
    TargetRef target;
    document.tracks = derive_tracks_from_legacy(document, target);
    document.target = target;
    if (!document.tracks.empty() && !document.measures.empty()) {
        const Track& track = document.tracks.front();
        if (track.measures.size() == document.measures.size()) {
            for (std::size_t index = 0; index < document.measures.size(); ++index) {
                document.measures[index].beats = track.measures[index].staves[0].beats;
            }
        }
    }
    return document;
}

} // namespace

common::Json to_json(const ScoreDocument& document) {
    if (!document.tracks.empty()) {
        return to_json_v2(document, document.tracks, document.target);
    }
    // 旧单轨内存文档：现场合成 target-only canonical 写出，不修改 document。
    TargetRef target;
    const std::vector<Track> tracks = derive_tracks_from_legacy(document, target);
    return to_json_v2(document, tracks, target);
}

[[noreturn]] void bad_json(const std::string& message) {
    throw std::runtime_error(message);
}

const common::Json& required_object(const common::Json& json, const char* key) {
    if (!json.contains(key) || !json.at(key).is_object()) {
        bad_json(std::string(key) + " 缺失或不是对象");
    }
    return json.at(key);
}

const common::Json& required_array(const common::Json& json, const char* key) {
    if (!json.contains(key) || !json.at(key).is_array()) {
        bad_json(std::string(key) + " 缺失或不是数组");
    }
    return json.at(key);
}

int required_int(const common::Json& json, const char* key) {
    if (!json.contains(key) || !json.at(key).is_number_integer()) {
        bad_json(std::string(key) + " 缺失或不是整数");
    }
    return json.at(key).get<int>();
}

int optional_int(const common::Json& json, const char* key, int fallback) {
    if (!json.contains(key)) {
        return fallback;
    }
    if (!json.at(key).is_number_integer()) {
        bad_json(std::string(key) + " 不是整数");
    }
    return json.at(key).get<int>();
}

bool optional_bool(const common::Json& json, const char* key, bool fallback) {
    if (!json.contains(key)) {
        return fallback;
    }
    if (!json.at(key).is_boolean()) {
        bad_json(std::string(key) + " 不是布尔值");
    }
    return json.at(key).get<bool>();
}

std::string optional_string(const common::Json& json, const char* key, std::string fallback = {}) {
    if (!json.contains(key)) {
        return fallback;
    }
    if (!json.at(key).is_string()) {
        bad_json(std::string(key) + " 不是字符串");
    }
    return json.at(key).get<std::string>();
}

std::string required_string(const common::Json& json, const char* key) {
    if (!json.contains(key) || !json.at(key).is_string()) {
        bad_json(std::string(key) + " 缺失或不是字符串");
    }
    return json.at(key).get<std::string>();
}

DurationValue duration_from_name(std::string_view name) {
    if (name == "whole")
        return DurationValue::kWhole;
    if (name == "half")
        return DurationValue::kHalf;
    if (name == "quarter")
        return DurationValue::kQuarter;
    if (name == "eighth")
        return DurationValue::kEighth;
    if (name == "sixteenth")
        return DurationValue::kSixteenth;
    if (name == "thirty_second")
        return DurationValue::kThirtySecond;
    if (name == "sixty_fourth")
        return DurationValue::kSixtyFourth;
    bad_json("未知时值: " + std::string(name));
}

NoteKind note_kind_from_name(std::string_view name) {
    if (name == "normal")
        return NoteKind::kNormal;
    if (name == "tie")
        return NoteKind::kTie;
    if (name == "dead")
        return NoteKind::kDead;
    bad_json("未知音符类型: " + std::string(name));
}

BeatKind beat_kind_from_name(std::string_view name) {
    if (name == "normal")
        return BeatKind::kNormal;
    if (name == "rest")
        return BeatKind::kRest;
    if (name == "empty")
        return BeatKind::kEmpty;
    bad_json("未知 beat 类型: " + std::string(name));
}

BarlineStyle barline_from_name(std::string_view name) {
    if (name == "single")
        return BarlineStyle::kSingle;
    if (name == "double")
        return BarlineStyle::kDouble;
    if (name == "final")
        return BarlineStyle::kFinal;
    bad_json("未知小节线类型: " + std::string(name));
}

SlideKind slide_from_name(std::string_view name) {
    if (name == "shiftSlideTo")
        return SlideKind::kShiftSlideTo;
    if (name == "legatoSlideTo")
        return SlideKind::kLegatoSlideTo;
    if (name == "outDownwards")
        return SlideKind::kOutDownwards;
    if (name == "outUpwards")
        return SlideKind::kOutUpwards;
    if (name == "intoFromBelow")
        return SlideKind::kIntoFromBelow;
    if (name == "intoFromAbove")
        return SlideKind::kIntoFromAbove;
    bad_json("未知滑音: " + std::string(name));
}

skeleton::Clef clef_from_name(std::string_view name) {
    if (name == "bass")
        return skeleton::Clef::kBass;
    if (name == "treble")
        return skeleton::Clef::kTreble;
    if (name == "unknown")
        return skeleton::Clef::kUnknown;
    bad_json("未知谱号: " + std::string(name));
}

skeleton::NavigationKind navigation_from_name(std::string_view name) {
    for (const skeleton::NavigationKind kind :
         {skeleton::NavigationKind::kSegno, skeleton::NavigationKind::kCoda,
          skeleton::NavigationKind::kFine, skeleton::NavigationKind::kDc,
          skeleton::NavigationKind::kDs, skeleton::NavigationKind::kToCoda}) {
        if (navigation_name(kind) == name) {
            return kind;
        }
    }
    bad_json("未知导航记号: " + std::string(name));
}

SlurKind slur_kind_from_name(std::string_view name) {
    for (const SlurKind kind : {SlurKind::kSlur, SlurKind::kHammerOn, SlurKind::kPullOff}) {
        if (slur_kind_name(kind) == name) {
            return kind;
        }
    }
    bad_json("未知连音类型: " + std::string(name));
}

common::Pitch pitch_from_json(const common::Json& json) {
    if (!json.is_object()) {
        bad_json("pitch 不是对象");
    }
    common::Pitch pitch;
    const std::string step_name = required_string(json, "step");
    const auto step = common::parse_pitch_step(step_name);
    if (!step.has_value()) {
        bad_json("未知 pitch step: " + step_name);
    }
    pitch.step = *step;
    pitch.alter = optional_int(json, "alter", 0);
    pitch.octave = required_int(json, "octave");
    pitch.midi = required_int(json, "midi");
    if (!common::pitch_valid(pitch)) {
        bad_json("pitch 的 midi 与 step/alter/octave 不一致或越界");
    }
    return pitch;
}

std::optional<KeySignature> optional_key_from_json(const common::Json& object, const char* key) {
    if (!object.contains(key) || object.at(key).is_null()) {
        return std::nullopt;
    }
    if (!object.at(key).is_object()) {
        bad_json(std::string(key) + " 不是对象或 null");
    }
    const common::Json& value = object.at(key);
    KeySignature signature;
    signature.fifths = required_int(value, "fifths");
    signature.major = optional_bool(value, "major", true);
    return signature;
}

std::vector<SlurSpan> slurs_from_json(const common::Json& item) {
    std::vector<SlurSpan> slurs;
    if (!item.contains("slurs")) {
        return slurs;
    }
    const common::Json& array = required_array(item, "slurs");
    for (const common::Json& slur_item : array) {
        if (!slur_item.is_object()) {
            bad_json("slurs 含非对象");
        }
        SlurSpan span;
        span.from_beat = required_int(slur_item, "from_beat");
        span.to_beat = required_int(slur_item, "to_beat");
        span.kind = slur_kind_from_name(required_string(slur_item, "kind"));
        slurs.push_back(span);
    }
    return slurs;
}

std::vector<skeleton::ClefChange> clef_changes_from_json(const common::Json& item) {
    std::vector<skeleton::ClefChange> changes;
    if (!item.contains("clef_changes")) {
        return changes;
    }
    const common::Json& array = required_array(item, "clef_changes");
    for (const common::Json& change : array) {
        if (!change.is_object()) {
            bad_json("clef_changes 含非对象");
        }
        skeleton::ClefChange entry;
        entry.measure = required_int(change, "measure");
        entry.clef = clef_from_name(required_string(change, "clef"));
        changes.push_back(entry);
    }
    return changes;
}

std::vector<KeyChange> key_changes_from_json(const common::Json& item) {
    std::vector<KeyChange> changes;
    if (!item.contains("key_changes")) {
        return changes;
    }
    const common::Json& array = required_array(item, "key_changes");
    for (const common::Json& change : array) {
        if (!change.is_object()) {
            bad_json("key_changes 含非对象");
        }
        KeyChange entry;
        entry.measure = required_int(change, "measure");
        if (change.contains("fifths") && !change.at("fifths").is_null()) {
            if (!change.at("fifths").is_number_integer()) {
                bad_json("key_changes fifths 必须是整数或 null");
            }
            entry.fifths = change.at("fifths").get<int>();
        }
        entry.major = optional_bool(change, "major", true);
        changes.push_back(std::move(entry));
    }
    return changes;
}

Note canonical_note_from_json(const common::Json& item) {
    if (!item.is_object()) {
        bad_json("note 不是对象");
    }
    Note note;
    note.staff = required_int(item, "staff");
    note.written_pitch = pitch_from_json(required_object(item, "pitch"));
    note.kind = note_kind_from_name(optional_string(item, "type", "normal"));
    note.ghost = optional_bool(item, "ghost", false);
    if (item.contains("tab") && !item.at("tab").is_null()) {
        const common::Json& tab = required_object(item, "tab");
        note.tab = common::TabPosition{required_int(tab, "string"), required_int(tab, "fret")};
        note.string = note.tab->string;
        note.fret = note.tab->fret;
    } else {
        note.string = 0;
        note.fret = 0;
    }
    if (item.contains("slides")) {
        const common::Json& slides = required_array(item, "slides");
        note.slides.reserve(slides.size());
        for (const common::Json& slide : slides) {
            if (!slide.is_string()) {
                bad_json("slides 含非字符串");
            }
            note.slides.push_back(slide_from_name(slide.get<std::string>()));
        }
    }
    return note;
}

Beat canonical_beat_from_json(const common::Json& item) {
    if (!item.is_object()) {
        bad_json("beat 不是对象");
    }
    Beat beat;
    beat.duration = duration_from_name(required_string(item, "duration"));
    beat.dotted = optional_bool(item, "dotted", false);
    beat.kind = beat_kind_from_name(optional_string(item, "kind", "normal"));
    beat.text = optional_string(item, "text");
    beat.voice = optional_int(item, "voice", 0);
    if (item.contains("notes")) {
        const common::Json& notes = required_array(item, "notes");
        beat.notes.reserve(notes.size());
        for (const common::Json& note_item : notes) {
            beat.notes.push_back(canonical_note_from_json(note_item));
        }
    }
    return beat;
}

StaffMeasure canonical_staff_measure_from_json(const common::Json& item) {
    if (!item.is_object()) {
        bad_json("staff measure 不是对象");
    }
    StaffMeasure measure;
    measure.clef = clef_from_name(optional_string(item, "clef", "unknown"));
    measure.key = optional_key_from_json(item, "key");
    const common::Json& beats = required_array(item, "beats");
    measure.beats.reserve(beats.size());
    for (const common::Json& beat : beats) {
        measure.beats.push_back(canonical_beat_from_json(beat));
    }
    measure.slurs = slurs_from_json(item);
    return measure;
}

Track canonical_track_from_json(const common::Json& item) {
    if (!item.is_object()) {
        bad_json("track 不是对象");
    }
    Track track;
    TrackHeader& header = track.header;
    header.id = required_string(item, "id");
    if (header.id.empty()) {
        bad_json("track id 为空");
    }
    header.name = optional_string(item, "name", header.id);
    const std::string instrument_name = required_string(item, "instrument");
    const auto instrument = common::parse_instrument(instrument_name);
    if (!instrument.has_value()) {
        bad_json("未知 instrument: " + instrument_name);
    }
    header.instrument = *instrument;
    header.transpose_semitones = required_int(item, "transpose_semitones");
    header.string_count = required_int(item, "string_count");
    const common::Json& tuning = required_array(item, "tuning");
    for (const common::Json& value : tuning) {
        if (!value.is_number_integer()) {
            bad_json("tuning 含非整数");
        }
        header.tuning.push_back(value.get<int>());
    }
    header.fret_count = required_int(item, "fret_count");
    header.clef_transpose = required_int(item, "clef_transpose");
    if (item.contains("program") && !item.at("program").is_null()) {
        if (!item.at("program").is_number_integer()) {
            bad_json("program 不是整数");
        }
        header.program = item.at("program").get<int>();
    }
    const common::Json& staves = required_array(item, "staves");
    track.staves.reserve(staves.size());
    for (const common::Json& staff_item : staves) {
        if (!staff_item.is_object()) {
            bad_json("staff 不是对象");
        }
        Staff staff;
        staff.index = optional_int(staff_item, "index", static_cast<int>(track.staves.size()));
        staff.clef = clef_from_name(optional_string(staff_item, "clef", "unknown"));
        staff.key = optional_key_from_json(staff_item, "key");
        staff.clef_changes = clef_changes_from_json(staff_item);
        staff.key_changes = key_changes_from_json(staff_item);
        track.staves.push_back(std::move(staff));
    }
    const common::Json& measures = required_array(item, "measures");
    track.measures.reserve(measures.size());
    for (const common::Json& measure_item : measures) {
        if (!measure_item.is_object()) {
            bad_json("track measure 不是对象");
        }
        TrackMeasure measure;
        measure.measure_index = required_int(measure_item, "measure_index");
        measure.present = optional_bool(measure_item, "present", true);
        const common::Json& staves_json = required_array(measure_item, "staves");
        measure.staves.reserve(staves_json.size());
        for (const common::Json& staff_measure : staves_json) {
            measure.staves.push_back(canonical_staff_measure_from_json(staff_measure));
        }
        track.measures.push_back(std::move(measure));
    }
    return track;
}

// v2 canonical 解析后回填旧目标投影（旧 writer / write 子命令在 T19 前继续使用）。
void build_legacy_projection(ScoreDocument& document) {
    const Track* target_track = nullptr;
    if (document.target.has_value()) {
        for (const Track& track : document.tracks) {
            if (track.header.id == document.target->track) {
                target_track = &track;
                break;
            }
        }
    }
    if (target_track == nullptr || document.target->staff < 0 ||
        document.target->staff >= static_cast<int>(target_track->staves.size()) ||
        target_track->measures.size() != document.measures.size()) {
        return;
    }
    const int staff_index = document.target->staff;
    document.header.string_count = target_track->header.string_count;
    document.header.tuning = target_track->header.tuning;
    document.header.fret_count = target_track->header.fret_count;
    document.header.clef_transpose = target_track->header.clef_transpose;
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        Measure& measure = document.measures[index];
        const TrackMeasure& track_measure = target_track->measures[index];
        if (!track_measure.present ||
            staff_index >= static_cast<int>(track_measure.staves.size())) {
            measure.clef = skeleton::Clef::kUnknown;
            measure.key_fifths = 0;
            measure.key_major = true;
            measure.beats.clear();
            measure.slurs.clear();
            continue;
        }
        const StaffMeasure& content = track_measure.staves[static_cast<std::size_t>(staff_index)];
        measure.clef = content.clef;
        if (content.key.has_value()) {
            measure.key_fifths = content.key->fifths;
            measure.key_major = content.key->major;
        } else {
            // 旧投影无法表达 unknown key（T23 前）；canonical 仍保留 null，validate 跳过 key 比对。
            measure.key_fifths = 0;
            measure.key_major = true;
        }
        measure.beats = content.beats;
        measure.slurs = content.slurs;
    }
}

ScoreDocument parse_v2_document(const common::Json& json) {
    ScoreDocument document;
    const common::Json& header = required_object(json, "header");
    document.header.title = optional_string(header, "title");
    document.header.artist = optional_string(header, "artist");
    document.header.tabber = optional_string(header, "tabber");
    document.header.tempo = optional_int(header, "tempo", 120);
    const common::Json& target = required_object(json, "target");
    TargetRef target_ref;
    target_ref.track = required_string(target, "track");
    if (target_ref.track.empty()) {
        bad_json("target.track 为空");
    }
    target_ref.staff = required_int(target, "staff");
    document.target = target_ref;
    const common::Json& measures = required_array(json, "measures");
    document.measures.reserve(measures.size());
    int position = 0;
    for (const common::Json& item : measures) {
        if (!item.is_object()) {
            bad_json("measures 含非对象");
        }
        ++position;
        Measure measure;
        measure.index = optional_int(item, "index", position);
        measure.source_index = optional_int(item, "source_index", 0);
        if (item.contains("time")) {
            const common::Json& time = required_object(item, "time");
            measure.time_beats = optional_int(time, "beats", 4);
            measure.time_beat_type = optional_int(time, "beat_type", 4);
        }
        measure.repeat_open = optional_bool(item, "repeat_open", false);
        measure.repeat_close = optional_int(item, "repeat_close", -1);
        measure.repeat_alternative = optional_int(item, "repeat_alternative", 0);
        measure.barline = barline_from_name(optional_string(item, "barline", "single"));
        document.measures.push_back(std::move(measure));
    }
    if (json.contains("navigations")) {
        const common::Json& navigations = required_array(json, "navigations");
        document.navigations.reserve(navigations.size());
        for (const common::Json& item : navigations) {
            if (!item.is_object()) {
                bad_json("navigations 含非对象");
            }
            skeleton::NavigationMark mark;
            mark.measure = required_int(item, "measure");
            mark.kind = navigation_from_name(required_string(item, "kind"));
            document.navigations.push_back(mark);
        }
    }
    const common::Json& tracks = required_array(json, "tracks");
    if (tracks.empty()) {
        bad_json("tracks 为空");
    }
    document.tracks.reserve(tracks.size());
    for (const common::Json& item : tracks) {
        document.tracks.push_back(canonical_track_from_json(item));
    }
    build_legacy_projection(document);
    return document;
}

ScoreDocument parse_legacy_document(const common::Json& json) {
    if (!json.is_object()) {
        bad_json("根不是对象");
    }
    ScoreDocument document;
    const common::Json& header = required_object(json, "header");
    document.header.title = optional_string(header, "title");
    document.header.artist = optional_string(header, "artist");
    document.header.tabber = optional_string(header, "tabber");
    document.header.string_count = required_int(header, "string_count");
    const common::Json& tuning = required_array(header, "tuning");
    document.header.tuning.reserve(tuning.size());
    for (const common::Json& value : tuning) {
        if (!value.is_number_integer()) {
            bad_json("tuning 含非整数");
        }
        document.header.tuning.push_back(value.get<int>());
    }
    document.header.fret_count = optional_int(header, "fret_count", 24);
    document.header.clef_transpose = optional_int(header, "clef_transpose", -12);
    document.header.tempo = optional_int(header, "tempo", 120);

    if (json.contains("navigations")) {
        const common::Json& navigations = required_array(json, "navigations");
        document.navigations.reserve(navigations.size());
        for (const common::Json& item : navigations) {
            if (!item.is_object()) {
                bad_json("navigations 含非对象");
            }
            skeleton::NavigationMark mark;
            mark.measure = required_int(item, "measure");
            mark.kind = navigation_from_name(required_string(item, "kind"));
            document.navigations.push_back(mark);
        }
    }

    const common::Json& measures = required_array(json, "measures");
    document.measures.reserve(measures.size());
    int position = 0;
    for (const common::Json& item : measures) {
        ++position;
        Measure measure;
        measure.index = optional_int(item, "index", position);
        measure.source_index = optional_int(item, "source_index", 0);
        if (item.contains("time")) {
            const common::Json& time = required_object(item, "time");
            measure.time_beats = optional_int(time, "beats", 4);
            measure.time_beat_type = optional_int(time, "beat_type", 4);
        }
        if (item.contains("key")) {
            const common::Json& key = required_object(item, "key");
            measure.key_fifths = optional_int(key, "fifths", 0);
            measure.key_major = optional_bool(key, "major", true);
        }
        measure.repeat_open = optional_bool(item, "repeat_open", false);
        measure.repeat_close = optional_int(item, "repeat_close", -1);
        measure.repeat_alternative = optional_int(item, "repeat_alternative", 0);
        measure.barline = barline_from_name(optional_string(item, "barline", "single"));
        measure.clef = clef_from_name(optional_string(item, "clef", "unknown"));
        if (item.contains("slurs")) {
            const common::Json& slurs = required_array(item, "slurs");
            measure.slurs.reserve(slurs.size());
            for (const common::Json& slur_item : slurs) {
                if (!slur_item.is_object()) {
                    bad_json("slurs 含非对象");
                }
                SlurSpan span;
                span.from_beat = required_int(slur_item, "from_beat");
                span.to_beat = required_int(slur_item, "to_beat");
                span.kind = slur_kind_from_name(required_string(slur_item, "kind"));
                measure.slurs.push_back(span);
            }
        }

        const common::Json& beats = required_array(item, "beats");
        measure.beats.reserve(beats.size());
        for (const common::Json& beat_item : beats) {
            Beat beat;
            beat.duration = duration_from_name(required_string(beat_item, "duration"));
            beat.dotted = optional_bool(beat_item, "dotted", false);
            beat.kind = beat_kind_from_name(optional_string(beat_item, "kind", "normal"));
            beat.text = optional_string(beat_item, "text");
            if (beat_item.contains("notes")) {
                const common::Json& notes = required_array(beat_item, "notes");
                beat.notes.reserve(notes.size());
                for (const common::Json& note_item : notes) {
                    Note note;
                    note.string = required_int(note_item, "string");
                    note.fret = required_int(note_item, "fret");
                    note.kind = note_kind_from_name(optional_string(note_item, "type", "normal"));
                    note.ghost = optional_bool(note_item, "ghost", false);
                    if (note_item.contains("slides")) {
                        const common::Json& slides = required_array(note_item, "slides");
                        note.slides.reserve(slides.size());
                        for (const common::Json& slide : slides) {
                            if (!slide.is_string()) {
                                bad_json("slides 含非字符串");
                            }
                            note.slides.push_back(slide_from_name(slide.get<std::string>()));
                        }
                    }
                    beat.notes.push_back(std::move(note));
                }
            }
            measure.beats.push_back(std::move(beat));
        }
        document.measures.push_back(std::move(measure));
    }
    return document;
}

common::Result<ScoreDocument> from_json(const common::Json& json) {
    try {
        if (!json.is_object()) {
            bad_json("根不是对象");
        }
        int version = 1;
        if (json.contains("schema_version")) {
            if (!json.at("schema_version").is_number_integer()) {
                bad_json("schema_version 不是整数");
            }
            version = json.at("schema_version").get<int>();
        }
        if (version == 1) {
            return migrate_legacy(parse_legacy_document(json));
        }
        if (version == 2) {
            return parse_v2_document(json);
        }
        bad_json("schema_version 不是 1 或 2");
    } catch (const std::exception& error) {
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  std::string("score_doc JSON: ") + error.what());
    }
}

common::Result<void> dump(const ScoreDocument& document, const common::DumpOptions& options) {
    if (!options.json || options.dir.empty()) {
        return {};
    }
    return common::write_json_file(options.dir / "score_doc.json", to_json(document), true);
}

common::Result<void> dump_alignment(const LayoutResult& layout,
                                    const common::DumpOptions& options) {
    if (!options.json || options.dir.empty()) {
        return {};
    }
    common::Json measures = common::Json::array();
    for (const MeasureAlignment& alignment : layout.alignment) {
        common::Json columns = common::Json::array();
        for (const AlignedColumn& column : alignment.columns) {
            columns.push_back(common::Json{{"x", column.x},
                                           {"event_index", column.event_index},
                                           {"tick", column.tick},
                                           {"status", column.status}});
        }
        measures.push_back(
            common::Json{{"measure_index", alignment.measure_index},
                         {"bar_ticks", alignment.bar_ticks},
                         {"beats_ticks", alignment.beats_ticks},
                         {"events_without_columns", alignment.events_without_columns},
                         {"columns_dropped", alignment.columns_dropped},
                         {"columns", std::move(columns)}});
    }
    const common::Json root{{"schema_version", 1},
                            {"policy", "monotone_dp; orphan_column=default_quarter_lossy; "
                                       "staff_only_note=staff_pitch_to_string_fret"},
                            {"measures", std::move(measures)}};
    return common::write_json_file(options.dir / "alignment.json", root, true);
}

} // namespace aiaomr::assemble
