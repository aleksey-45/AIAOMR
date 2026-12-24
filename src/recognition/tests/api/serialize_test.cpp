#include "catch_amalgamated.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;
using aiaomr::recognition::ImageProfile;
using common::Instrument;
using common::RowDisposition;
using common::RowKind;
using common::RowSpec;
using common::SystemRowPattern;

namespace {

RowSpec row_of(RowKind kind, Instrument instrument = Instrument::kUnknown) {
    RowSpec row;
    row.kind = kind;
    row.instrument = instrument;
    return row;
}

SystemRowPattern pattern_of(std::vector<RowSpec> rows) {
    SystemRowPattern pattern;
    pattern.rows = std::move(rows);
    return pattern;
}

} // namespace

TEST_CASE("profile schema version is current by default and stale versions are rejected",
          "[recognition][serialize]") {
    ImageProfile profile;
    REQUIRE(aiaomr::recognition::validate_profile(profile).ok());

    for (const char* stale_version : {"1", "2"}) {
        profile.schema_version = stale_version;
        auto stale = aiaomr::recognition::validate_profile(profile);
        REQUIRE_FALSE(stale.ok());
        REQUIRE(stale.error().code == common::ErrorCode::kVlmSchema);
        REQUIRE(stale.error().message.find("schema_version") != std::string::npos);
    }
}

TEST_CASE("instrument names roundtrip and transposition table matches plan §3.2",
          "[recognition][row_spec]") {
    const std::pair<Instrument, const char*> table[] = {
        {Instrument::kUnknown, "unknown"},
        {Instrument::kBass, "bass"},
        {Instrument::kGuitar, "guitar"},
        {Instrument::kVocal, "vocal"},
        {Instrument::kKeys, "keys"},
        {Instrument::kPiano, "piano"},
        {Instrument::kTrombone, "trombone"},
        {Instrument::kTrumpet, "trumpet"},
        {Instrument::kSopranoSax, "soprano_sax"},
        {Instrument::kAltoSax, "alto_sax"},
        {Instrument::kTenorSax, "tenor_sax"},
        {Instrument::kBaritoneSax, "baritone_sax"},
        {Instrument::kSax, "sax"},
        {Instrument::kDrums, "drums"},
        {Instrument::kOther, "other"},
    };
    for (const auto& [instrument, name] : table) {
        CHECK(std::string(common::instrument_name(instrument)) == name);
        CHECK(common::parse_instrument(name) == instrument);
    }
    CHECK_FALSE(common::parse_instrument("soprano").has_value());

    CHECK(common::default_transpose_semitones(Instrument::kBass) == -12);
    CHECK(common::default_transpose_semitones(Instrument::kGuitar) == -12);
    for (const Instrument instrument :
         {Instrument::kVocal, Instrument::kKeys, Instrument::kPiano, Instrument::kTrombone}) {
        CHECK(common::default_transpose_semitones(instrument) == 0);
    }
    CHECK(common::default_transpose_semitones(Instrument::kTrumpet) == -2);
    CHECK(common::default_transpose_semitones(Instrument::kSopranoSax) == -2);
    CHECK(common::default_transpose_semitones(Instrument::kAltoSax) == -9);
    CHECK(common::default_transpose_semitones(Instrument::kTenorSax) == -14);
    CHECK(common::default_transpose_semitones(Instrument::kBaritoneSax) == -21);
    for (const Instrument instrument :
         {Instrument::kSax, Instrument::kOther, Instrument::kUnknown, Instrument::kDrums}) {
        CHECK_FALSE(common::default_transpose_semitones(instrument).has_value());
    }
    CHECK_FALSE(common::resolve_transpose_semitones(Instrument::kSax, std::nullopt).has_value());
    CHECK(common::resolve_transpose_semitones(Instrument::kSax, -9) == -9);
    CHECK(common::resolve_transpose_semitones(Instrument::kOther, 5) == 5);
    CHECK(common::resolve_transpose_semitones(Instrument::kTrumpet, 3) == 3);
    CHECK_FALSE(common::instrument_is_pitched(Instrument::kDrums));
    CHECK_FALSE(common::instrument_is_pitched(Instrument::kUnknown));
    CHECK(common::instrument_is_pitched(Instrument::kAltoSax));
}

TEST_CASE("RowPlan JSON roundtrip keeps per-system rows, binding and row metadata",
          "[recognition][row_spec]") {
    common::RowPlan plan;
    SystemRowPattern first =
        pattern_of({row_of(RowKind::kStaff, Instrument::kBass), row_of(RowKind::kTab)});
    first.rows[0].track = "bass";
    first.rows[0].transpose_semitones = -12;
    first.binding = common::SystemBinding{2, 1};
    plan.patterns.push_back(first);

    SystemRowPattern second =
        pattern_of({row_of(RowKind::kStaff, Instrument::kVocal),
                    row_of(RowKind::kStaff, Instrument::kBass), row_of(RowKind::kTab)});
    second.rows[0].disposition = RowDisposition::kDrop;
    second.rows[1].target = true;
    plan.patterns.push_back(second);

    const common::Json json = common::row_plan_to_json(plan);
    REQUIRE(json["patterns"].size() == 2);
    CHECK(json["patterns"][0]["binding"]["page"] == 2);
    CHECK(json["patterns"][0]["binding"]["system"] == 1);
    CHECK(json["patterns"][0]["rows"][0]["track"] == "bass");
    CHECK(json["patterns"][0]["rows"][0]["transpose_semitones"] == -12);
    CHECK(json["patterns"][1]["rows"][0]["disposition"] == "drop");
    CHECK_FALSE(json["patterns"][1].contains("binding"));

    auto parsed = common::row_plan_from_json(json);
    REQUIRE(parsed.ok());
    CHECK(parsed.value() == plan);
    CHECK(common::legacy_rows(plan) == std::vector<RowKind>{RowKind::kStaff, RowKind::kTab});
}

TEST_CASE("RowPlan validation bounds rows and explicit target", "[recognition][row_spec]") {
    common::RowPlan legacy =
        common::row_plan_from_kinds({RowKind::kStaff, RowKind::kTab, RowKind::kNumber});
    REQUIRE(common::validate_row_plan(legacy).ok());
    REQUIRE(legacy.patterns.size() == 1);
    CHECK_FALSE(legacy.patterns[0].binding.has_value());
    CHECK(common::legacy_rows(legacy) ==
          std::vector<RowKind>{RowKind::kStaff, RowKind::kTab, RowKind::kNumber});

    SystemRowPattern too_many = pattern_of(std::vector<RowSpec>(17, row_of(RowKind::kStaff)));
    CHECK_FALSE(common::validate_row_plan(common::RowPlan{{too_many}}).ok());

    SystemRowPattern sixteen = pattern_of(std::vector<RowSpec>(16, row_of(RowKind::kStaff)));
    CHECK(common::validate_row_plan(common::RowPlan{{sixteen}}).ok());

    SystemRowPattern two_targets = pattern_of(
        {row_of(RowKind::kStaff, Instrument::kBass), row_of(RowKind::kStaff, Instrument::kVocal)});
    two_targets.rows[0].target = true;
    two_targets.rows[1].target = true;
    CHECK_FALSE(common::validate_row_plan(common::RowPlan{{two_targets}}).ok());

    SystemRowPattern drop_target = pattern_of({row_of(RowKind::kStaff, Instrument::kBass)});
    drop_target.rows[0].target = true;
    drop_target.rows[0].disposition = RowDisposition::kDrop;
    CHECK_FALSE(common::validate_row_plan(common::RowPlan{{drop_target}}).ok());

    SystemRowPattern empty_pattern;
    CHECK_FALSE(common::validate_row_plan(common::RowPlan{{empty_pattern}}).ok());

    SystemRowPattern bound = pattern_of({row_of(RowKind::kStaff, Instrument::kBass)});
    bound.binding = common::SystemBinding{1, 1};
    CHECK_FALSE(common::validate_row_plan(common::RowPlan{{bound, bound}}).ok());
}

TEST_CASE("default track layout follows plan §3.2 grouping and ambiguity rules",
          "[recognition][row_spec]") {
    // bass + TAB
    auto layout = common::resolve_track_layout(
        pattern_of({row_of(RowKind::kStaff, Instrument::kBass), row_of(RowKind::kTab)}));
    REQUIRE(layout.ok());
    REQUIRE(layout.value().tracks.size() == 1);
    CHECK(layout.value().tracks[0].id == "bass");
    CHECK(layout.value().tracks[0].transpose_semitones == -12);
    CHECK(layout.value().tracks[0].row_indices == std::vector<std::size_t>{0});

    // vocal + bass + TAB: first appearance order; number row is layout-only.
    layout = common::resolve_track_layout(pattern_of(
        {row_of(RowKind::kStaff, Instrument::kVocal), row_of(RowKind::kStaff, Instrument::kBass),
         row_of(RowKind::kTab), row_of(RowKind::kNumber)}));
    REQUIRE(layout.ok());
    REQUIRE(layout.value().tracks.size() == 2);
    CHECK(layout.value().tracks[0].id == "vocal");
    CHECK(layout.value().tracks[0].transpose_semitones == 0);
    CHECK(layout.value().tracks[1].id == "bass");
    CHECK(layout.value().tracks[1].row_indices == std::vector<std::size_t>{1});

    // keys/piano adjacent pair merges into one track with staff 0/1.
    for (const Instrument instrument : {Instrument::kKeys, Instrument::kPiano}) {
        layout = common::resolve_track_layout(
            pattern_of({row_of(RowKind::kStaff, instrument), row_of(RowKind::kStaff, instrument),
                        row_of(RowKind::kTab)}));
        REQUIRE(layout.ok());
        REQUIRE(layout.value().tracks.size() == 1);
        CHECK(layout.value().tracks[0].id == common::instrument_name(instrument));
        CHECK(layout.value().tracks[0].row_indices == std::vector<std::size_t>{0, 1});
    }

    // explicit @track splits the same instrument into tracks in row order.
    SystemRowPattern split = pattern_of({row_of(RowKind::kStaff, Instrument::kGuitar),
                                         row_of(RowKind::kStaff, Instrument::kGuitar)});
    split.rows[0].track = "lead";
    split.rows[1].track = "rhythm";
    layout = common::resolve_track_layout(split);
    REQUIRE(layout.ok());
    REQUIRE(layout.value().tracks.size() == 2);
    CHECK(layout.value().tracks[0].id == "lead");
    CHECK(layout.value().tracks[1].id == "rhythm");

    // explicit * target with omitted instrument defaults to bass.
    SystemRowPattern explicit_target =
        pattern_of({row_of(RowKind::kStaff), row_of(RowKind::kStaff, Instrument::kVocal)});
    explicit_target.rows[0].target = true;
    layout = common::resolve_track_layout(explicit_target);
    REQUIRE(layout.ok());
    REQUIRE(layout.value().tracks.size() == 2);
    CHECK(layout.value().tracks[0].instrument == Instrument::kBass);
    CHECK(layout.value().tracks[0].transpose_semitones == -12);

    // other/sax need explicit transposition; drums/unknown are not writable kept tracks.
    SystemRowPattern other = pattern_of({row_of(RowKind::kStaff, Instrument::kOther)});
    other.rows[0].transpose_semitones = 5;
    layout = common::resolve_track_layout(other);
    REQUIRE(layout.ok());
    CHECK(layout.value().tracks[0].transpose_semitones == 5);

    SystemRowPattern alto = pattern_of({row_of(RowKind::kStaff, Instrument::kAltoSax)});
    layout = common::resolve_track_layout(alto);
    REQUIRE(layout.ok());
    CHECK(layout.value().tracks[0].transpose_semitones == -9);

    CHECK_FALSE(
        common::resolve_track_layout(pattern_of({row_of(RowKind::kStaff, Instrument::kSax)})).ok());
    CHECK_FALSE(
        common::resolve_track_layout(pattern_of({row_of(RowKind::kStaff, Instrument::kOther)}))
            .ok());
    CHECK_FALSE(
        common::resolve_track_layout(pattern_of({row_of(RowKind::kStaff, Instrument::kDrums)}))
            .ok());
    CHECK_FALSE(common::resolve_track_layout(pattern_of({row_of(RowKind::kStaff)})).ok());

    // drop rows (including drums) do not form tracks; ambiguity errors for implicit duplicates.
    SystemRowPattern dropped =
        pattern_of({row_of(RowKind::kStaff, Instrument::kDrums),
                    row_of(RowKind::kStaff, Instrument::kBass), row_of(RowKind::kTab)});
    dropped.rows[0].disposition = RowDisposition::kDrop;
    layout = common::resolve_track_layout(dropped);
    REQUIRE(layout.ok());
    REQUIRE(layout.value().tracks.size() == 1);

    CHECK_FALSE(
        common::resolve_track_layout(pattern_of({row_of(RowKind::kStaff, Instrument::kGuitar),
                                                 row_of(RowKind::kStaff, Instrument::kGuitar)}))
            .ok());
    CHECK_FALSE(
        common::resolve_track_layout(pattern_of({row_of(RowKind::kStaff, Instrument::kKeys),
                                                 row_of(RowKind::kStaff, Instrument::kBass),
                                                 row_of(RowKind::kStaff, Instrument::kKeys)}))
            .ok());
    CHECK_FALSE(
        common::resolve_track_layout(pattern_of({row_of(RowKind::kStaff, Instrument::kKeys),
                                                 row_of(RowKind::kStaff, Instrument::kKeys),
                                                 row_of(RowKind::kStaff, Instrument::kKeys)}))
            .ok());

    SystemRowPattern mixed = pattern_of({row_of(RowKind::kStaff, Instrument::kGuitar),
                                         row_of(RowKind::kStaff, Instrument::kGuitar)});
    mixed.rows[1].track = "lead";
    CHECK_FALSE(common::resolve_track_layout(mixed).ok());

    SystemRowPattern conflict = pattern_of({row_of(RowKind::kStaff, Instrument::kVocal),
                                            row_of(RowKind::kStaff, Instrument::kGuitar)});
    conflict.rows[0].track = "x";
    conflict.rows[1].track = "x";
    CHECK_FALSE(common::resolve_track_layout(conflict).ok());

    SystemRowPattern id_conflict =
        pattern_of({row_of(RowKind::kStaff, Instrument::kGuitar),
                    row_of(RowKind::kStaff, Instrument::kVocal), row_of(RowKind::kTab)});
    id_conflict.rows[0].track = "vocal";
    CHECK_FALSE(common::resolve_track_layout(id_conflict).ok());
}

TEST_CASE("instrument registry covers rock/orchestra common set and fretted/TAB defaults",
          "[recognition][row_spec]") {
    const std::pair<Instrument, const char*> added[] = {
        {Instrument::kElectricPiano, "electric_piano"},
        {Instrument::kOrgan, "organ"},
        {Instrument::kHarpsichord, "harpsichord"},
        {Instrument::kFlute, "flute"},
        {Instrument::kPiccolo, "piccolo"},
        {Instrument::kOboe, "oboe"},
        {Instrument::kEnglishHorn, "english_horn"},
        {Instrument::kClarinet, "clarinet"},
        {Instrument::kBassClarinet, "bass_clarinet"},
        {Instrument::kBassoon, "bassoon"},
        {Instrument::kContrabassoon, "contrabassoon"},
        {Instrument::kFrenchHorn, "french_horn"},
        {Instrument::kBassTrombone, "bass_trombone"},
        {Instrument::kTuba, "tuba"},
        {Instrument::kViolin, "violin"},
        {Instrument::kViola, "viola"},
        {Instrument::kCello, "cello"},
        {Instrument::kDoubleBass, "double_bass"},
        {Instrument::kHarp, "harp"},
    };
    for (const auto& [instrument, name] : added) {
        CHECK(std::string(common::instrument_name(instrument)) == name);
        CHECK(common::parse_instrument(name) == instrument);
        CHECK(common::instrument_is_pitched(instrument));
        CHECK_FALSE(common::instrument_has_tab(instrument));
        CHECK(common::default_string_count(instrument) == 0);
        CHECK_FALSE(common::default_tuning(instrument, 4).has_value());
    }
    CHECK(common::parse_instrument("electric_guitar") == Instrument::kGuitar);
    CHECK(common::parse_instrument("bass_guitar") == Instrument::kBass);
    CHECK(common::parse_instrument("french_horn") == Instrument::kFrenchHorn);
    CHECK(common::parse_instrument("horn") == Instrument::kFrenchHorn);
    CHECK(common::parse_instrument("contrabass") == Instrument::kDoubleBass);
    CHECK(common::parse_instrument("violoncello") == Instrument::kCello);
    CHECK(common::parse_instrument("synth") == Instrument::kKeys);

    CHECK(common::default_transpose_semitones(Instrument::kPiccolo) == 12);
    CHECK(common::default_transpose_semitones(Instrument::kEnglishHorn) == -7);
    CHECK(common::default_transpose_semitones(Instrument::kFrenchHorn) == -7);
    CHECK(common::default_transpose_semitones(Instrument::kClarinet) == -2);
    CHECK(common::default_transpose_semitones(Instrument::kBassClarinet) == -14);
    CHECK(common::default_transpose_semitones(Instrument::kDoubleBass) == -12);
    CHECK(common::default_transpose_semitones(Instrument::kContrabassoon) == -12);
    CHECK(common::default_transpose_semitones(Instrument::kViolin) == 0);
    CHECK(common::default_transpose_semitones(Instrument::kOrgan) == 0);

    CHECK(common::instrument_has_tab(Instrument::kBass));
    CHECK(common::instrument_has_tab(Instrument::kGuitar));
    CHECK(common::default_string_count(Instrument::kBass) == 4);
    CHECK(common::default_string_count(Instrument::kGuitar) == 6);
    CHECK(common::default_tuning(Instrument::kBass, 4) == std::vector<int>{28, 33, 38, 43});
    CHECK(common::default_tuning(Instrument::kGuitar, 6) ==
          std::vector<int>{40, 45, 50, 55, 59, 64});
    CHECK(common::default_tuning(Instrument::kGuitar, 7) ==
          std::vector<int>{35, 40, 45, 50, 55, 59, 64});
    CHECK_FALSE(common::default_tuning(Instrument::kGuitar, 4).has_value());

    CHECK(common::default_staves(Instrument::kPiano) == 2);
    CHECK(common::default_staves(Instrument::kOrgan) == 2);
    CHECK(common::default_staves(Instrument::kHarp) == 2);
    CHECK(common::default_staves(Instrument::kViolin) == 1);
    CHECK(common::default_staves(Instrument::kGuitar) == 1);
    CHECK(common::default_staves(Instrument::kUnknown) == 0);
    CHECK(common::default_program(Instrument::kViolin) == 40);
    CHECK(common::default_program(Instrument::kFlute) == 73);
    CHECK(common::default_program(Instrument::kFrenchHorn) == 60);
    CHECK(common::default_program(Instrument::kGuitar) == 25);
    CHECK_FALSE(common::default_program(Instrument::kUnknown).has_value());
}
