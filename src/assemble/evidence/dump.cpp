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

} // namespace

common::Json to_json(const ScoreDocument& document) {
    common::Json json;
    json["schema_version"] = 1;
    json["layer"] = "writers";

    const ScoreHeader& header = document.header;
    json["header"] = common::Json{{"title", header.title},
                                  {"artist", header.artist},
                                  {"tabber", header.tabber},
                                  {"string_count", header.string_count},
                                  {"tuning", header.tuning},
                                  {"fret_count", header.fret_count},
                                  {"clef_transpose", header.clef_transpose},
                                  {"tempo", header.tempo}};

    common::Json measures = common::Json::array();
    for (const Measure& measure : document.measures) {
        common::Json measure_json{
            {"index", measure.index},
            {"source_index", measure.source_index},
            {"time",
             common::Json{{"beats", measure.time_beats}, {"beat_type", measure.time_beat_type}}},
            {"key", common::Json{{"fifths", measure.key_fifths}, {"major", measure.key_major}}},
            {"clef", clef_name(measure.clef)},
            {"repeat_open", measure.repeat_open},
            {"repeat_close", measure.repeat_close},
            {"repeat_alternative", measure.repeat_alternative},
            {"barline", barline_name(measure.barline)},
        };
        common::Json slurs = common::Json::array();
        for (const SlurSpan& slur : measure.slurs) {
            slurs.push_back(common::Json{{"from_beat", slur.from_beat},
                                         {"to_beat", slur.to_beat},
                                         {"kind", slur_kind_name(slur.kind)}});
        }
        measure_json["slurs"] = std::move(slurs);
        common::Json beats = common::Json::array();
        for (const Beat& beat : measure.beats) {
            common::Json beat_json{{"duration", duration_name(beat.duration)},
                                   {"dotted", beat.dotted},
                                   {"kind", beat_kind_name(beat.kind)}};
            if (!beat.text.empty()) {
                beat_json["text"] = beat.text;
            }
            common::Json notes = common::Json::array();
            for (const Note& note : beat.notes) {
                common::Json note_json{{"string", note.string},
                                       {"fret", note.fret},
                                       {"type", note_kind_name(note.kind)},
                                       {"ghost", note.ghost}};
                if (!note.slides.empty()) {
                    common::Json slides = common::Json::array();
                    for (const SlideKind slide : note.slides) {
                        slides.push_back(std::string(slide_name(slide)));
                    }
                    note_json["slides"] = std::move(slides);
                }
                notes.push_back(std::move(note_json));
            }
            beat_json["notes"] = std::move(notes);
            beats.push_back(std::move(beat_json));
        }
        measure_json["beats"] = std::move(beats);
        measures.push_back(std::move(measure_json));
    }
    json["measures"] = std::move(measures);
    common::Json navigations = common::Json::array();
    for (const skeleton::NavigationMark& mark : document.navigations) {
        navigations.push_back(
            common::Json{{"measure", mark.measure}, {"kind", navigation_name(mark.kind)}});
    }
    json["navigations"] = std::move(navigations);
    return json;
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

common::Result<ScoreDocument> from_json(const common::Json& json) {
    try {
        if (!json.is_object()) {
            bad_json("根不是对象");
        }
        if (json.contains("schema_version") && json.at("schema_version").get<int>() != 1) {
            bad_json("schema_version 不是 1");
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
                        note.kind =
                            note_kind_from_name(optional_string(note_item, "type", "normal"));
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
