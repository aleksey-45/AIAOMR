#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"

// dump schema 守卫：skeleton.json 的字段名/类型是对外契约（Python assessment、review 工具都读它）。
// 改字段先改这里，再改 docs/spec/skeleton_spec.md §5。

namespace skeleton = aiaomr::skeleton;
namespace common = aiaomr::common;

TEST_CASE("skeleton.json：空结果也带完整骨架字段") {
    const common::Json json = skeleton::to_json(skeleton::SkeletonResult{});
    CHECK(json.at("schema_version") == 1);
    CHECK(json.at("layer") == "skeleton");
    CHECK(json.at("string_count") == 0);
    for (const char* key : {"clef", "key", "clef_changes", "time_signatures", "key_changes",
                            "barlines", "repeat_counts", "endings", "navigations",
                            "multi_rests", "time_sig_events", "signature_glyphs"}) {
        INFO("meta." << key);
        CHECK(json["meta"].contains(key));
    }
    CHECK(json["meta"]["key"].is_null());
    CHECK(json["meta"]["time_signatures"].is_array());
    CHECK(json["systems"].is_array());
    CHECK(json["measures"].is_array());
    CHECK(json["warnings"].is_array());
}

TEST_CASE("skeleton.json：1 系统 1 格的关键字段") {
    skeleton::SkeletonResult result;
    result.meta.string_count = 4;
    result.meta.clef = skeleton::Clef::kBass;
    result.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});

    skeleton::SystemLayout system;
    system.index = 1;
    system.page = 0;
    system.band = common::Rect{0, 0, 400, 200};
    system.deg = 20.0f;
    skeleton::SystemRow staff_row;
    staff_row.kind = skeleton::RowKind::kStaff;
    staff_row.lines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
    staff_row.clef = skeleton::Clef::kBass;
    staff_row.clef_explicit = true;
    staff_row.beats = 4;
    staff_row.beat_type = 4;
    staff_row.time_explicit = true;
    system.rows.push_back(staff_row);
    skeleton::SystemRow tab_row;
    tab_row.kind = skeleton::RowKind::kTab;
    tab_row.lines = {120.0f, 140.0f, 160.0f, 180.0f};
    system.rows.push_back(tab_row);
    result.meta.systems.push_back(system);

    skeleton::TimeSigEvent event;
    event.measure = 1;
    event.page = 0;
    event.system = 1;
    event.source = skeleton::TimeSigSource::kHeader;
    event.beats = 4;
    event.beat_type = 4;
    event.confidence = 0.9;
    result.meta.time_sig_events.push_back(event);

    skeleton::SignatureGlyph glyph;
    glyph.measure = 1;
    glyph.page = 0;
    glyph.system = 1;
    glyph.kind = skeleton::SignatureKind::kClef;
    glyph.box = common::Rect{2, 10, 30, 80};
    glyph.clef = skeleton::Clef::kBass;
    glyph.confidence = 0.9;
    result.meta.signature_glyphs.push_back(glyph);

    skeleton::MeasureCrop crop;
    crop.index = 1;
    crop.page = 0;
    crop.system = 1;
    crop.box = common::Rect{0, 0, 100, 200};
    crop.deg = 20.0f;
    crop.multi_rest_count = 1;
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    crop.time_source = skeleton::TimeSigSource::kHeader;
    crop.glyph_exclusions.push_back(common::Rect{1, 2, 3, 4});
    result.measures.push_back(crop);

    const common::Json json = skeleton::to_json(result);
    REQUIRE(json["systems"].size() == 1);
    const common::Json& json_system = json["systems"][0];
    CHECK(json_system["index"] == 1);
    CHECK(json_system["page"] == 0);
    CHECK(json_system["deg"].is_number());
    CHECK(json_system["band"].size() == 4);
    REQUIRE(json_system["rows"].size() == 2);
    CHECK(json_system["rows"][0]["kind"] == "staff");
    CHECK(json_system["rows"][0]["lines"].size() == 5);
    CHECK(json_system["rows"][0]["beats"] == 4);
    CHECK(json_system["rows"][0]["beat_type"] == 4);
    CHECK(json_system["rows"][0]["time_explicit"] == true);
    CHECK(json_system["rows"][1]["kind"] == "tab");
    CHECK(json_system["rows"][1]["lines"].size() == 4);
    CHECK_FALSE(json_system.contains("staff_lines"));
    CHECK_FALSE(json_system.contains("tab_lines"));

    REQUIRE(json["meta"]["signature_glyphs"].size() == 1);
    const common::Json& json_glyph = json["meta"]["signature_glyphs"][0];
    CHECK(json_glyph["measure"] == 1);
    CHECK(json_glyph["kind"] == "clef");
    CHECK(json_glyph["clef"] == "bass");
    CHECK(json_glyph["box"].size() == 4);
    CHECK(json_glyph["confidence"].is_number());

    REQUIRE(json["meta"]["time_sig_events"].size() == 1);
    const common::Json& json_event = json["meta"]["time_sig_events"][0];
    CHECK(json_event["source"] == "header");
    CHECK(json_event["box"].size() == 4);
    CHECK_FALSE(json_event.contains("kind"));

    REQUIRE(json["measures"].size() == 1);
    const common::Json& json_measure = json["measures"][0];
    CHECK(json_measure["index"] == 1);
    CHECK(json_measure["multi_rest_count"] == 1);
    CHECK(json_measure["header_clipped"] == false);
    REQUIRE(json_measure.contains("time"));
    CHECK(json_measure["time"]["beats"] == 4);
    CHECK(json_measure["time"]["beat_type"] == 4);
    CHECK(json_measure["time"]["source"] == "header");
    REQUIRE(json_measure.contains("glyph_exclusions"));
    CHECK(json_measure["glyph_exclusions"].size() == 1);
}
