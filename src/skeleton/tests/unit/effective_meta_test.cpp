// T23：逐行/逐轨生效 meta 传播：header 初始证据 + 系统内变化 → 每显示格生效 clef/key，
// meta.tracks 形状（T03/T30 对齐）、unknown≠0、known 0 合法、legacy 合成与 JSON 输出。
#include "catch_amalgamated.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../api/internal.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

skeleton::SystemRow staff_row(int row_index, const char* track, int staff, skeleton::Clef clef,
                              bool clef_explicit, int key_fifths, bool key_explicit,
                              bool target = false) {
    skeleton::SystemRow row;
    row.kind = common::RowKind::kStaff;
    (void)row_index;
    row.track = track;
    row.staff = staff;
    row.target = target;
    row.clef = clef;
    row.clef_explicit = clef_explicit;
    row.key_fifths = key_fifths;
    row.key_explicit = key_explicit;
    return row;
}

skeleton::SystemRow tab_row(int row_index, const char* track, int staff) {
    skeleton::SystemRow row;
    row.kind = common::RowKind::kTab;
    (void)row_index;
    row.track = track;
    row.staff = staff;
    return row;
}

// 多行路径：MeasureRow 初值来自 SystemRow header 证据（与 skeleton fill_multi_row_crops 同形）。
skeleton::MeasureCrop crop_with_rows(int index, int system, const skeleton::SystemLayout& layout) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.system = system;
    int row_index = 0;
    for (const skeleton::SystemRow& row : layout.rows) {
        skeleton::MeasureRow measure_row;
        measure_row.kind = row.kind;
        measure_row.track = row.track;
        measure_row.staff = row.staff;
        measure_row.target = row.target;
        measure_row.row_index = row_index;
        measure_row.clef = row.clef;
        measure_row.clef_explicit = row.clef_explicit;
        measure_row.key_fifths = row.key_fifths;
        measure_row.key_explicit = row.key_explicit;
        crop.rows.push_back(std::move(measure_row));
        ++row_index;
    }
    return crop;
}

skeleton::SignatureGlyph glyph(int measure, int row_index, skeleton::SignatureKind kind,
                               skeleton::Clef clef, int fifths, double confidence = 1.0) {
    skeleton::SignatureGlyph item;
    item.measure = measure;
    item.row_index = row_index;
    item.kind = kind;
    item.clef = clef;
    item.fifths = fifths;
    item.confidence = confidence;
    return item;
}

const skeleton::StaffMeta* staff_meta(const skeleton::ScoreMeta& meta, const char* track,
                                      int staff) {
    for (const skeleton::TrackMeta& item : meta.tracks) {
        if (item.track != track) {
            continue;
        }
        for (const skeleton::StaffMeta& entry : item.staves) {
            if (entry.staff == staff) {
                return &entry;
            }
        }
    }
    return nullptr;
}

const skeleton::MeasureRow* measure_row(const skeleton::SkeletonResult& result, int measure,
                                        const char* track, int staff) {
    for (const skeleton::MeasureCrop& crop : result.measures) {
        if (crop.index != measure) {
            continue;
        }
        for (const skeleton::MeasureRow& row : crop.rows) {
            if (row.kind == common::RowKind::kStaff && row.track == track && row.staff == staff) {
                return &row;
            }
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("T23: 逐 staff 生效 clef/key 传播（header 初始 + 系统内变化 + 继承）",
          "[skeleton][meta][t23]") {
    skeleton::SkeletonResult result;
    result.meta.string_count = 4;
    result.meta.target_track = "bass";
    result.meta.target_staff = 0;
    result.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});

    skeleton::SystemLayout system1;
    system1.index = 1;
    system1.rows.push_back(staff_row(0, "vocal", 0, skeleton::Clef::kTreble, true, 2, true));
    system1.rows.push_back(
        staff_row(1, "bass", 0, skeleton::Clef::kBass, true, -2, true, /*target=*/true));
    system1.rows.push_back(tab_row(2, "bass", 0));
    result.meta.systems.push_back(system1);

    skeleton::SystemLayout system2;
    system2.index = 2;
    // 第二系统 bass 未重印谱号/调号：继承上一系统生效值（explicit=false）。
    system2.rows.push_back(staff_row(0, "bass", 0, skeleton::Clef::kUnknown, false, 0, false,
                                     /*target=*/true));
    system2.rows.push_back(tab_row(1, "bass", 0));
    result.meta.systems.push_back(system2);

    result.measures.push_back(crop_with_rows(1, 1, system1));
    result.measures.push_back(crop_with_rows(2, 1, system1));
    result.measures.push_back(crop_with_rows(3, 2, system2));
    result.measures.push_back(crop_with_rows(4, 2, system2));

    // 变化在显示格 index：m2 vocal 换低音谱号；m2 bass 换 G；m3 bass 换 C/Am（fifths=0 合法）；
    // 同格 m3 低置信（0.4）调号字形是未读出，不得当 0/变化；m4 两次变化回退到前值 → 不记。
    const std::vector<skeleton::SignatureGlyph> glyphs = {
        glyph(2, 0, skeleton::SignatureKind::kClef, skeleton::Clef::kBass, 0),
        glyph(2, 1, skeleton::SignatureKind::kKey, skeleton::Clef::kUnknown, 1),
        glyph(3, 0, skeleton::SignatureKind::kKey, skeleton::Clef::kUnknown, 0),
        glyph(3, 0, skeleton::SignatureKind::kKey, skeleton::Clef::kUnknown, -4, 0.4),
        glyph(4, 0, skeleton::SignatureKind::kKey, skeleton::Clef::kUnknown, 2),
        glyph(4, 0, skeleton::SignatureKind::kKey, skeleton::Clef::kUnknown, 0),
    };
    detail::propagate_effective_meta(result, glyphs);

    REQUIRE(result.meta.tracks.size() == 2);
    CHECK(result.meta.tracks[0].track == "vocal");
    CHECK(result.meta.tracks[1].track == "bass");
    const skeleton::StaffMeta* vocal = staff_meta(result.meta, "vocal", 0);
    const skeleton::StaffMeta* bass = staff_meta(result.meta, "bass", 0);
    REQUIRE(vocal != nullptr);
    REQUIRE(bass != nullptr);
    CHECK(vocal->clef == skeleton::Clef::kTreble);
    REQUIRE(vocal->key.has_value());
    CHECK(vocal->key->fifths == 2);
    CHECK(vocal->key_changes.empty());
    REQUIRE(vocal->clef_changes.size() == 1);
    CHECK(vocal->clef_changes[0].measure == 2);
    CHECK(vocal->clef_changes[0].clef == skeleton::Clef::kBass);

    CHECK(bass->clef == skeleton::Clef::kBass);
    REQUIRE(bass->key.has_value());
    CHECK(bass->key->fifths == -2);
    CHECK(bass->clef_changes.empty());
    REQUIRE(bass->key_changes.size() == 2);
    CHECK(bass->key_changes[0].measure == 2);
    CHECK(bass->key_changes[0].fifths == 1);
    CHECK(bass->key_changes[1].measure == 3);
    CHECK(bass->key_changes[1].fifths == 0);

    // MeasureRow 生效值：m2 bass key=1；m3 bass key=0（known，不是 unknown）；m4 回退后仍 0。
    const skeleton::MeasureRow* bass_m1 = measure_row(result, 1, "bass", 0);
    const skeleton::MeasureRow* bass_m2 = measure_row(result, 2, "bass", 0);
    const skeleton::MeasureRow* bass_m3 = measure_row(result, 3, "bass", 0);
    const skeleton::MeasureRow* bass_m4 = measure_row(result, 4, "bass", 0);
    REQUIRE(bass_m1 != nullptr);
    REQUIRE(bass_m2 != nullptr);
    REQUIRE(bass_m3 != nullptr);
    REQUIRE(bass_m4 != nullptr);
    CHECK(bass_m1->key_fifths == -2);
    CHECK(bass_m1->key_explicit);
    CHECK(bass_m2->key_fifths == 1);
    CHECK(bass_m2->key_explicit);
    CHECK(bass_m3->key_fifths == 0);
    CHECK(bass_m3->key_explicit);
    CHECK(bass_m4->key_fifths == 0);
    CHECK(bass_m4->key_explicit);
    CHECK(bass_m1->clef == skeleton::Clef::kBass);
    CHECK(bass_m1->clef_explicit);

    const skeleton::MeasureRow* vocal_m1 = measure_row(result, 1, "vocal", 0);
    const skeleton::MeasureRow* vocal_m2 = measure_row(result, 2, "vocal", 0);
    REQUIRE(vocal_m1 != nullptr);
    REQUIRE(vocal_m2 != nullptr);
    CHECK(vocal_m1->clef == skeleton::Clef::kTreble);
    CHECK(vocal_m2->clef == skeleton::Clef::kBass);
    CHECK(vocal_m1->key_fifths == 2);
    CHECK(vocal_m2->key_fifths == 2);

    // SystemRow 生效值：system2 bass 首格（m3）的生效值，即使 header 未重印也 known。
    const skeleton::SystemRow& bass_system2 = result.meta.systems[1].rows[0];
    CHECK(bass_system2.clef == skeleton::Clef::kBass);
    CHECK(bass_system2.clef_explicit);
    CHECK(bass_system2.key_fifths == 0);
    CHECK(bass_system2.key_explicit);
    CHECK(result.meta.systems[0].rows[1].key_fifths == -2);

    // 旧全局字段保持原值（未因 per-row 传播被改写/覆盖）；tracks 才是逐轨真相。
    CHECK(result.meta.clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(result.meta.key.has_value());
    CHECK(result.meta.clef_changes.empty());
    CHECK(result.meta.key_changes.empty());

    // JSON：meta.tracks 形状 + 旧全局字段兼容 + 顶层 shared time；measures/systems 行生效值。
    const common::Json json = skeleton::to_json(result);
    REQUIRE(json["meta"]["tracks"].is_array());
    REQUIRE(json["meta"]["tracks"].size() == 2);
    const common::Json& vocal_json = json["meta"]["tracks"][0];
    CHECK(vocal_json["track"] == "vocal");
    REQUIRE(vocal_json["staves"].size() == 1);
    CHECK(vocal_json["staves"][0]["staff"] == 0);
    CHECK(vocal_json["staves"][0]["clef"] == "treble");
    CHECK(vocal_json["staves"][0]["key"]["fifths"] == 2);
    CHECK(vocal_json["staves"][0]["key"]["major"] == true);
    CHECK(vocal_json["staves"][0]["key_changes"].empty());
    REQUIRE(vocal_json["staves"][0]["clef_changes"].size() == 1);
    CHECK(vocal_json["staves"][0]["clef_changes"][0]["measure"] == 2);
    CHECK(vocal_json["staves"][0]["clef_changes"][0]["clef"] == "bass");
    const common::Json& bass_json = json["meta"]["tracks"][1];
    CHECK(bass_json["track"] == "bass");
    CHECK(bass_json["staves"][0]["clef"] == "bass");
    CHECK(bass_json["staves"][0]["key"]["fifths"] == -2);
    REQUIRE(bass_json["staves"][0]["key_changes"].size() == 2);
    CHECK(bass_json["staves"][0]["key_changes"][1]["measure"] == 3);
    CHECK(bass_json["staves"][0]["key_changes"][1]["fifths"] == 0);
    CHECK(bass_json["staves"][0]["key_changes"][1]["major"] == true);
    CHECK(json["meta"].contains("clef"));
    CHECK(json["meta"].contains("key"));
    CHECK(json["meta"].contains("clef_changes"));
    CHECK(json["meta"].contains("key_changes"));
    REQUIRE(json["meta"]["time_signatures"].size() == 1);
    CHECK(json["meta"]["time_signatures"][0]["beats"] == 4);
    // measures[1] 是 m2：bass 行 key_fifths=1；m3 bass 行 key_fifths=0 且 key_explicit=true。
    CHECK(json["measures"][1]["rows"][1]["key_fifths"] == 1);
    CHECK(json["measures"][1]["rows"][1]["key_explicit"] == true);
    CHECK(json["measures"][2]["rows"][0]["key_fifths"] == 0);
    CHECK(json["measures"][2]["rows"][0]["key_explicit"] == true);
    CHECK(json["measures"][2]["rows"][0]["clef"] == "bass");
    CHECK(json["systems"][1]["rows"][0]["key_explicit"] == true);
    CHECK(json["systems"][1]["rows"][0]["key_fifths"] == 0);
}

TEST_CASE("T23: 首个已知值=初始（未知格保持 unknown≠0；后续显式值不当 change）",
          "[skeleton][meta][t23]") {
    skeleton::SkeletonResult result;
    result.meta.target_track = "bass";
    result.meta.target_staff = 0;

    skeleton::SystemLayout system1;
    system1.index = 1;
    // m1/m2：header 未读出（unknown）；m2 由系统内字形首次读出 → 初始不是 change。
    system1.rows.push_back(
        staff_row(0, "bass", 0, skeleton::Clef::kUnknown, false, 0, false, true));
    system1.rows.push_back(staff_row(1, "vocal", 0, skeleton::Clef::kUnknown, false, 0, false));
    system1.rows.push_back(tab_row(2, "bass", 0));
    result.meta.systems.push_back(system1);

    skeleton::SystemLayout system2;
    system2.index = 2;
    // m3：vocal 首次显式 treble/2 → 初始（不是 change）；bass 未重印继承。
    system2.rows.push_back(staff_row(0, "vocal", 0, skeleton::Clef::kTreble, true, 2, true));
    system2.rows.push_back(
        staff_row(1, "bass", 0, skeleton::Clef::kUnknown, false, 0, false, true));
    system2.rows.push_back(tab_row(2, "bass", 0));
    result.meta.systems.push_back(system2);

    result.measures.push_back(crop_with_rows(1, 1, system1));
    result.measures.push_back(crop_with_rows(2, 1, system1));
    result.measures.push_back(crop_with_rows(3, 2, system2));
    result.measures.push_back(crop_with_rows(4, 2, system2));
    const std::vector<skeleton::SignatureGlyph> glyphs = {
        glyph(2, 0, skeleton::SignatureKind::kClef, skeleton::Clef::kBass, 0),
        glyph(2, 0, skeleton::SignatureKind::kKey, skeleton::Clef::kUnknown, -2),
    };
    detail::propagate_effective_meta(result, glyphs);

    const skeleton::StaffMeta* bass = staff_meta(result.meta, "bass", 0);
    const skeleton::StaffMeta* vocal = staff_meta(result.meta, "vocal", 0);
    REQUIRE(bass != nullptr);
    REQUIRE(vocal != nullptr);
    CHECK(bass->clef == skeleton::Clef::kBass);
    REQUIRE(bass->key.has_value());
    CHECK(bass->key->fifths == -2);
    CHECK(bass->clef_changes.empty());
    CHECK(bass->key_changes.empty());
    CHECK(vocal->clef == skeleton::Clef::kTreble);
    REQUIRE(vocal->key.has_value());
    CHECK(vocal->key->fifths == 2);
    CHECK(vocal->clef_changes.empty());
    CHECK(vocal->key_changes.empty());

    // m1：bass/vocal 都未知（clef unknown / key_explicit=false，key_fifths 占位 0 不作真值）。
    const skeleton::MeasureRow* bass_m1 = measure_row(result, 1, "bass", 0);
    const skeleton::MeasureRow* vocal_m1 = measure_row(result, 1, "vocal", 0);
    const skeleton::MeasureRow* bass_m2 = measure_row(result, 2, "bass", 0);
    const skeleton::MeasureRow* vocal_m2 = measure_row(result, 2, "vocal", 0);
    const skeleton::MeasureRow* vocal_m3 = measure_row(result, 3, "vocal", 0);
    REQUIRE(bass_m1 != nullptr);
    REQUIRE(vocal_m1 != nullptr);
    REQUIRE(bass_m2 != nullptr);
    REQUIRE(vocal_m2 != nullptr);
    REQUIRE(vocal_m3 != nullptr);
    CHECK(bass_m1->clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(bass_m1->clef_explicit);
    CHECK_FALSE(bass_m1->key_explicit);
    CHECK(vocal_m1->clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(vocal_m1->key_explicit);
    CHECK(bass_m2->clef == skeleton::Clef::kBass);
    CHECK(bass_m2->clef_explicit);
    CHECK(bass_m2->key_fifths == -2);
    CHECK(bass_m2->key_explicit);
    CHECK(vocal_m2->clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(vocal_m2->key_explicit);
    CHECK(vocal_m3->clef == skeleton::Clef::kTreble);
    CHECK(vocal_m3->key_fifths == 2);
    CHECK(vocal_m3->key_explicit);

    // JSON：tracks 初始=首个已知值；未知不会落成 fifths=0。
    const common::Json json = skeleton::to_json(result);
    REQUIRE(json["meta"]["tracks"].size() == 2);
    CHECK(json["meta"]["tracks"][0]["track"] == "bass");
    CHECK(json["meta"]["tracks"][0]["staves"][0]["key"]["fifths"] == -2);
    CHECK(json["meta"]["tracks"][1]["track"] == "vocal");
    CHECK(json["meta"]["tracks"][1]["staves"][0]["key"]["fifths"] == 2);
    // m1 行：key_explicit=false（未知≠0）；m2 bass 行已知 -2。
    CHECK(json["measures"][0]["rows"][0]["key_explicit"] == false);
    CHECK(json["measures"][0]["rows"][2]["key_explicit"] == false);
    CHECK(json["measures"][1]["rows"][0]["clef"] == "bass");
    CHECK(json["measures"][1]["rows"][0]["key_fifths"] == -2);
    CHECK(json["measures"][1]["rows"][0]["key_explicit"] == true);
}

TEST_CASE("T23: 从未读出的轨/ staff → tracks key=null、clef unknown（不当 0/不猜）",
          "[skeleton][meta][t23]") {
    skeleton::SkeletonResult result;
    skeleton::SystemLayout system1;
    system1.index = 1;
    system1.rows.push_back(staff_row(0, "keys", 0, skeleton::Clef::kUnknown, false, 0, false));
    system1.rows.push_back(staff_row(1, "keys", 1, skeleton::Clef::kUnknown, false, 0, false));
    system1.rows.push_back(staff_row(2, "bass", 0, skeleton::Clef::kBass, true, 0, true, true));
    system1.rows.push_back(tab_row(3, "bass", 0));
    result.meta.systems.push_back(system1);
    result.measures.push_back(crop_with_rows(1, 1, system1));
    detail::propagate_effective_meta(result, {});

    const skeleton::StaffMeta* keys0 = staff_meta(result.meta, "keys", 0);
    const skeleton::StaffMeta* keys1 = staff_meta(result.meta, "keys", 1);
    const skeleton::StaffMeta* bass = staff_meta(result.meta, "bass", 0);
    REQUIRE(keys0 != nullptr);
    REQUIRE(keys1 != nullptr);
    REQUIRE(bass != nullptr);
    CHECK(keys0->clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(keys0->key.has_value());
    CHECK(keys1->clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(keys1->key.has_value());
    // bass 显式 fifths=0 是合法 C/Am 已知调，不是 unknown。
    REQUIRE(bass->key.has_value());
    CHECK(bass->key->fifths == 0);

    const common::Json json = skeleton::to_json(result);
    const common::Json& keys_json = json["meta"]["tracks"][0];
    CHECK(keys_json["track"] == "keys");
    REQUIRE(keys_json["staves"].size() == 2);
    CHECK(keys_json["staves"][0]["staff"] == 0);
    CHECK(keys_json["staves"][0]["clef"] == "unknown");
    CHECK(keys_json["staves"][0]["key"].is_null());
    CHECK(keys_json["staves"][1]["staff"] == 1);
    CHECK(keys_json["staves"][1]["key"].is_null());
    const common::Json& bass_json = json["meta"]["tracks"][1];
    CHECK(bass_json["staves"][0]["key"]["fifths"] == 0);
    CHECK(json["measures"][0]["rows"][0]["key_explicit"] == false);
    CHECK(json["measures"][0]["rows"][2]["key_explicit"] == true);
    CHECK(json["measures"][0]["rows"][2]["key_fifths"] == 0);
}

TEST_CASE("T23: legacy 单 staff+TAB（rows 空）由全局 meta 合成 meta.tracks/系统行生效值",
          "[skeleton][meta][t23]") {
    skeleton::SkeletonResult result;
    result.meta.string_count = 4;
    result.meta.target_track = "bass";
    result.meta.target_staff = 0;
    result.meta.clef = skeleton::Clef::kBass;
    result.meta.key = skeleton::KeySignature{1, -2, true};
    result.meta.key_changes.push_back(skeleton::KeySignature{2, 1, true});
    result.meta.clef_changes.push_back(skeleton::ClefChange{3, skeleton::Clef::kTreble});
    result.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    for (int index = 1; index <= 3; ++index) {
        skeleton::SystemLayout system;
        system.index = index;
        skeleton::SystemRow staff;
        staff.kind = common::RowKind::kStaff;
        staff.track = "bass";
        staff.staff = 0;
        staff.target = true;
        system.rows.push_back(staff);
        skeleton::SystemRow tab;
        tab.kind = common::RowKind::kTab;
        tab.track = "bass";
        tab.staff = 0;
        system.rows.push_back(tab);
        result.meta.systems.push_back(system);

        skeleton::MeasureCrop crop;
        crop.index = index;
        crop.system = index;
        result.measures.push_back(crop); // legacy pair：rows 为空
    }
    detail::propagate_effective_meta(result, {});

    REQUIRE(result.meta.tracks.size() == 1);
    CHECK(result.meta.tracks[0].track == "bass");
    REQUIRE(result.meta.tracks[0].staves.size() == 1);
    const skeleton::StaffMeta& staff = result.meta.tracks[0].staves[0];
    CHECK(staff.staff == 0);
    CHECK(staff.clef == skeleton::Clef::kBass);
    REQUIRE(staff.key.has_value());
    CHECK(staff.key->fifths == -2);
    REQUIRE(staff.key_changes.size() == 1);
    CHECK(staff.key_changes[0].measure == 2);
    CHECK(staff.key_changes[0].fifths == 1);
    REQUIRE(staff.clef_changes.size() == 1);
    CHECK(staff.clef_changes[0].measure == 3);
    CHECK(staff.clef_changes[0].clef == skeleton::Clef::kTreble);

    // 系统行生效值 = 全局曲线在系统首显示格的取值（m2 key 1；m3 clef treble）。
    CHECK(result.meta.systems[0].rows[0].clef == skeleton::Clef::kBass);
    CHECK(result.meta.systems[0].rows[0].key_fifths == -2);
    CHECK(result.meta.systems[1].rows[0].key_fifths == 1);
    CHECK(result.meta.systems[2].rows[0].clef == skeleton::Clef::kTreble);
    CHECK(result.meta.systems[2].rows[0].clef_explicit);

    const common::Json json = skeleton::to_json(result);
    REQUIRE(json["meta"]["tracks"].size() == 1);
    CHECK(json["meta"]["tracks"][0]["track"] == "bass");
    CHECK(json["meta"]["tracks"][0]["staves"][0]["key"]["fifths"] == -2);
    CHECK(json["meta"]["tracks"][0]["staves"][0]["key_changes"][0]["measure"] == 2);
    CHECK(json["meta"]["tracks"][0]["staves"][0]["clef_changes"][0]["clef"] == "treble");
    // 旧全局字段原样保留给 legacy 目标路径/旧消费者；measures[].rows 仍为空。
    CHECK(json["meta"]["clef"] == "bass");
    CHECK(json["meta"]["key"]["fifths"] == -2);
    CHECK(json["meta"]["key_changes"][0]["fifths"] == 1);
    CHECK(json["meta"]["clef_changes"][0]["clef"] == "treble");
    CHECK(json["measures"][0]["rows"].empty());
    CHECK(json["systems"][2]["rows"][0]["clef"] == "treble");
    CHECK(json["systems"][2]["rows"][0]["clef_explicit"] == true);
}
