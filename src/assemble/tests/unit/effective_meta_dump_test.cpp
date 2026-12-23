// T23：canonical 逐轨/逐 staff 生效 clef/key 的 dump/roundtrip/validate：
// treble、clef_changes、key=null（unknown≠0）、fifths=0 真实换调、非目标轨独立变化。
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;

namespace {

assemble::Beat whole_rest() {
    assemble::Beat beat;
    beat.duration = assemble::DurationValue::kWhole;
    beat.kind = assemble::BeatKind::kRest;
    return beat;
}

assemble::StaffMeasure staff_measure(skeleton::Clef clef,
                                     const std::optional<assemble::KeySignature>& key) {
    assemble::StaffMeasure measure;
    measure.clef = clef;
    measure.key = key;
    measure.beats.push_back(whole_rest());
    return measure;
}

assemble::TrackMeasure track_measure(int index, const std::optional<assemble::KeySignature>& key,
                                     skeleton::Clef clef = skeleton::Clef::kBass) {
    assemble::TrackMeasure measure;
    measure.measure_index = index;
    measure.present = true;
    measure.staves.push_back(staff_measure(clef, key));
    return measure;
}

assemble::TrackHeader base_header(const char* id, const char* name, common::Instrument instrument) {
    assemble::TrackHeader header;
    header.id = id;
    header.name = name;
    header.instrument = instrument;
    header.transpose_semitones = 0;
    header.string_count = 0;
    header.fret_count = 24;
    header.clef_transpose = 0;
    return header;
}

// 3 小节、3 轨：bass(target：Bb → C/Am(0) → unknown；m3 换 treble)、
// vocal(非目标：m1 treble→m2 bass 换谱号；m3 D→C/Am)、keys(非目标：key 一直 unknown=null)。
assemble::ScoreDocument effective_document() {
    assemble::ScoreDocument document;
    document.header.title = "Effective Meta";
    document.header.artist = "AIAOMR";
    document.header.tabber = "aiaomr";
    document.header.tempo = 120;
    for (int index = 1; index <= 3; ++index) {
        assemble::Measure measure;
        measure.index = index;
        measure.source_index = index;
        measure.time_beats = 4;
        measure.time_beat_type = 4;
        document.measures.push_back(std::move(measure));
    }

    assemble::Track bass;
    bass.header = base_header("bass", "Bass", common::Instrument::kBass);
    bass.header.transpose_semitones = -12;
    bass.header.string_count = 4;
    bass.header.tuning = {28, 33, 38, 43};
    bass.header.clef_transpose = -12;
    bass.header.program = 33;
    assemble::Staff bass_staff;
    bass_staff.index = 0;
    bass_staff.clef = skeleton::Clef::kBass;
    bass_staff.key = assemble::KeySignature{-2, true};
    bass_staff.key_changes.push_back(assemble::KeyChange{2, 0, true});
    bass_staff.key_changes.push_back(assemble::KeyChange{3, std::nullopt, true});
    bass_staff.clef_changes.push_back(skeleton::ClefChange{3, skeleton::Clef::kTreble});
    bass.staves.push_back(std::move(bass_staff));
    bass.measures.push_back(track_measure(1, assemble::KeySignature{-2, true}));
    bass.measures.push_back(track_measure(2, assemble::KeySignature{0, true}));
    bass.measures.push_back(track_measure(3, std::nullopt, skeleton::Clef::kTreble));

    assemble::Track vocal;
    vocal.header = base_header("vocal", "Vocal", common::Instrument::kVocal);
    assemble::Staff vocal_staff;
    vocal_staff.index = 0;
    vocal_staff.clef = skeleton::Clef::kTreble;
    vocal_staff.key = assemble::KeySignature{2, true};
    vocal_staff.clef_changes.push_back(skeleton::ClefChange{2, skeleton::Clef::kBass});
    vocal_staff.key_changes.push_back(assemble::KeyChange{3, 0, true});
    vocal.staves.push_back(std::move(vocal_staff));
    vocal.measures.push_back(
        track_measure(1, assemble::KeySignature{2, true}, skeleton::Clef::kTreble));
    vocal.measures.push_back(track_measure(2, assemble::KeySignature{2, true}));
    vocal.measures.push_back(track_measure(3, assemble::KeySignature{0, true}));

    assemble::Track keys;
    keys.header = base_header("keys", "Keys", common::Instrument::kKeys);
    assemble::Staff keys_staff;
    keys_staff.index = 0;
    keys_staff.clef = skeleton::Clef::kTreble;
    keys_staff.key.reset(); // unknown（≠ 0）
    keys.staves.push_back(std::move(keys_staff));
    keys.measures.push_back(track_measure(1, std::nullopt, skeleton::Clef::kTreble));
    keys.measures.push_back(track_measure(2, std::nullopt, skeleton::Clef::kTreble));
    keys.measures.push_back(track_measure(3, std::nullopt, skeleton::Clef::kTreble));

    document.tracks = {std::move(vocal), std::move(bass), std::move(keys)};
    document.target = assemble::TargetRef{"bass", 0};
    return document;
}

} // namespace

TEST_CASE("T23: canonical 逐 staff 生效 clef/key 校验、JSON 形状与 roundtrip",
          "[assemble][track][meta][t23]") {
    const assemble::ScoreDocument document = effective_document();
    const assemble::ScoreValidation validation = assemble::validate_score(document);
    CHECK(validation.errors.empty());

    const common::Json json = assemble::to_json(document);
    REQUIRE(json.at("tracks").size() == 3);
    const common::Json& bass = json.at("tracks")[1];
    CHECK(bass.at("id") == "bass");
    CHECK(bass.at("staves")[0].at("clef") == "bass");
    CHECK(bass.at("staves")[0].at("key").at("fifths") == -2);
    REQUIRE(bass.at("staves")[0].at("key_changes").size() == 2);
    CHECK(bass.at("staves")[0].at("key_changes")[0].at("measure") == 2);
    CHECK(bass.at("staves")[0].at("key_changes")[0].at("fifths") == 0); // 真实 C/Am 变化
    CHECK(bass.at("staves")[0].at("key_changes")[1].at("measure") == 3);
    CHECK_FALSE(bass.at("staves")[0].at("key_changes")[1].contains("fifths")); // unknown ≠ 0
    REQUIRE(bass.at("staves")[0].at("clef_changes").size() == 1);
    CHECK(bass.at("staves")[0].at("clef_changes")[0].at("measure") == 3);
    CHECK(bass.at("staves")[0].at("clef_changes")[0].at("clef") == "treble");
    // 每小节生效 clef/key：m2 fifths=0（已知）；m3 key=null 且 clef=treble。
    CHECK(bass.at("measures")[1].at("staves")[0].at("key").at("fifths") == 0);
    CHECK(bass.at("measures")[2].at("staves")[0].at("key").is_null());
    CHECK(bass.at("measures")[2].at("staves")[0].at("clef") == "treble");

    const common::Json& vocal = json.at("tracks")[0];
    CHECK(vocal.at("id") == "vocal");
    CHECK(vocal.at("staves")[0].at("clef") == "treble");
    CHECK(vocal.at("staves")[0].at("key").at("fifths") == 2);
    REQUIRE(vocal.at("staves")[0].at("clef_changes").size() == 1);
    CHECK(vocal.at("staves")[0].at("clef_changes")[0].at("measure") == 2);
    CHECK(vocal.at("staves")[0].at("clef_changes")[0].at("clef") == "bass");
    CHECK(vocal.at("measures")[0].at("staves")[0].at("clef") == "treble");
    CHECK(vocal.at("measures")[1].at("staves")[0].at("clef") == "bass");
    CHECK(vocal.at("measures")[1].at("staves")[0].at("key").at("fifths") == 2);
    CHECK(vocal.at("measures")[2].at("staves")[0].at("key").at("fifths") == 0);

    const common::Json& keys = json.at("tracks")[2];
    CHECK(keys.at("staves")[0].at("key").is_null());
    CHECK(keys.at("staves")[0].at("key_changes").empty());
    CHECK(keys.at("measures")[0].at("staves")[0].at("key").is_null());
    CHECK(keys.at("measures")[1].at("staves")[0].at("key").is_null());

    const auto parsed = assemble::from_json(json);
    REQUIRE(parsed.ok());
    const assemble::ScoreDocument& roundtrip = parsed.value();
    CHECK(assemble::validate_score(roundtrip).errors.empty());
    REQUIRE(roundtrip.tracks.size() == 3);
    CHECK(roundtrip.tracks[1].staves[0].key == (assemble::KeySignature{-2, true}));
    REQUIRE(roundtrip.tracks[1].staves[0].key_changes.size() == 2);
    CHECK(roundtrip.tracks[1].staves[0].key_changes[0].fifths == std::optional<int>{0});
    CHECK_FALSE(roundtrip.tracks[1].staves[0].key_changes[1].fifths.has_value());
    CHECK(roundtrip.tracks[1].staves[0].clef_changes[0].clef == skeleton::Clef::kTreble);
    CHECK_FALSE(roundtrip.tracks[1].measures[2].staves[0].key.has_value());
    CHECK(roundtrip.tracks[1].measures[2].staves[0].clef == skeleton::Clef::kTreble);
    CHECK(roundtrip.tracks[0].measures[0].staves[0].clef == skeleton::Clef::kTreble);
    CHECK(roundtrip.tracks[0].measures[1].staves[0].clef == skeleton::Clef::kBass);
    CHECK_FALSE(roundtrip.tracks[2].staves[0].key.has_value());
    CHECK_FALSE(roundtrip.tracks[2].measures[0].staves[0].key.has_value());
    CHECK(assemble::to_json(roundtrip) == json);
}

TEST_CASE("T23: dump(score_doc.json) 写出逐 staff 生效 meta，可读回一致",
          "[assemble][track][meta][dump][t23]") {
    const assemble::ScoreDocument document = effective_document();
    // 相对工作目录（仓库根/构建目录均在 workspace 内）：不依赖 TMP/TEMP 环境（sandbox 下
    // 用户 Temp 可能不可写）；测试结束清理。
    const std::filesystem::path dir =
        std::filesystem::path("build") / "tmp" / "t23_effective_meta_dump";
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
    std::filesystem::create_directories(dir);
    const auto dumped = assemble::dump(document, common::DumpOptions{dir, false, true});
    REQUIRE(dumped.ok());
    const std::filesystem::path path = dir / "score_doc.json";
    REQUIRE(std::filesystem::is_regular_file(path));
    const auto parsed_file = common::parse_json_file(path);
    REQUIRE(parsed_file.ok());
    CHECK(parsed_file.value() == assemble::to_json(document));
    const common::Json& json = parsed_file.value();
    CHECK(json.at("tracks")[1].at("staves")[0].at("clef") == "bass");
    CHECK(json.at("tracks")[1].at("measures")[2].at("staves")[0].at("key").is_null());
    CHECK(json.at("tracks")[1].at("measures")[2].at("staves")[0].at("clef") == "treble");
    CHECK(json.at("tracks")[2].at("staves")[0].at("key").is_null());
    const auto parsed = assemble::from_json(json);
    REQUIRE(parsed.ok());
    CHECK(assemble::validate_score(parsed.value()).errors.empty());
    std::filesystem::remove_all(dir, ignored);
}
