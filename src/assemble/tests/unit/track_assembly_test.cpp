// assemble T18B：per-track 接线（T15 行元数据 → canonical Track/Staff/内容/缺席；旧目标投影不变）。
#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "catch_amalgamated.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;

using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;

namespace {

skeleton::SkeletonResult make_skeleton_with_crops(std::vector<skeleton::MeasureCrop> crops) {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = std::move(crops);
    return skeleton;
}

measure::MeasureResult make_tab_measures(const std::vector<int>& indices,
                                         const std::vector<std::vector<int>>& frets) {
    measure::MeasureResult result;
    for (std::size_t cell = 0; cell < indices.size(); ++cell) {
        measure::MeasureCell entry;
        measure::MeasureData data;
        data.index = indices[cell];
        data.time_beats = 4;
        data.time_beat_type = 4;
        for (std::size_t column = 0; column < frets[cell].size(); ++column) {
            measure::TabColumn tab_column;
            tab_column.x_ratio = 0.2f + static_cast<float>(column) * 0.2f;
            measure::TabNote note;
            note.string = 1;
            note.fret = frets[cell][column];
            tab_column.notes.push_back(note);
            data.columns.push_back(std::move(tab_column));
        }
        entry.measure = std::move(data);
        result.cells.push_back(std::move(entry));
    }
    return result;
}

skeleton::SystemRow staff_row(skeleton::SystemLayout& system, common::TrackId track, int staff,
                              common::Instrument instrument, std::optional<int> transpose,
                              bool target, skeleton::Clef clef, int key_fifths, bool key_explicit) {
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.track = std::move(track);
    row.staff = staff;
    row.instrument = instrument;
    row.transpose_semitones = transpose;
    row.target = target;
    row.clef = clef;
    row.clef_explicit = clef != skeleton::Clef::kUnknown;
    row.key_fifths = key_fifths;
    row.key_explicit = key_explicit;
    system.rows.push_back(row);
    return row;
}

skeleton::SystemRow tab_row(skeleton::SystemLayout& system, common::TrackId track, int staff,
                            common::Instrument instrument, int transpose) {
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kTab;
    row.track = std::move(track);
    row.staff = staff;
    row.instrument = instrument;
    row.transpose_semitones = transpose;
    row.target = false;
    system.rows.push_back(row);
    return row;
}

void fill_crop_rows(skeleton::MeasureCrop& crop, const skeleton::SystemLayout& system) {
    for (const skeleton::SystemRow& row : system.rows) {
        skeleton::MeasureRow measure_row;
        measure_row.kind = row.kind;
        measure_row.track = row.track;
        measure_row.staff = row.staff;
        measure_row.instrument = row.instrument;
        measure_row.transpose_semitones = row.transpose_semitones;
        measure_row.target = row.target;
        measure_row.clef = row.clef;
        measure_row.clef_explicit = row.clef_explicit;
        measure_row.key_fifths = row.key_fifths;
        measure_row.key_explicit = row.key_explicit;
        crop.rows.push_back(std::move(measure_row));
    }
}

assemble::WriterMetadata tempo_metadata() {
    assemble::WriterMetadata metadata = make_metadata("Track", "A", 4);
    metadata.tempo = 120;
    return metadata;
}

// 旧单轨（合成）路径：T15 meta.systems 为空；沿用旧 meta key/clef changes 曲线。
skeleton::SkeletonResult legacy_skeleton() {
    skeleton::SkeletonResult skeleton = make_skeleton_with_crops({make_crop(1), make_crop(2)});
    skeleton.meta.clef = skeleton::Clef::kBass;
    skeleton.meta.key = skeleton::KeySignature{1, -2, true};                 // Bb
    skeleton.meta.key_changes.push_back(skeleton::KeySignature{2, 1, true}); // G
    skeleton.meta.clef_changes.push_back(skeleton::ClefChange{2, skeleton::Clef::kUnknown});
    return skeleton;
}

// 多行：system1 = vocal + piano(2 staff) + bass + tab；system2 = piano + bass + tab（vocal 缺席）。
// target track = bass，位于 tracks[2]（不是首轨）；global meta.clef/key 故意与目标行不同。
skeleton::SkeletonResult multi_row_skeleton(std::vector<skeleton::MeasureCrop>& crops) {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.target_track = "bass";
    skeleton.meta.target_staff = 0;
    skeleton.meta.clef = skeleton::Clef::kUnknown;
    skeleton.meta.key = skeleton::KeySignature{1, -4, true}; // global Ab：目标不得读取
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});

    skeleton::SystemLayout system1;
    system1.index = 1;
    staff_row(system1, "vocal", 0, common::Instrument::kVocal, 0, false, skeleton::Clef::kBass, 0,
              true);
    staff_row(system1, "piano", 0, common::Instrument::kPiano, 0, false, skeleton::Clef::kBass, 0,
              false);
    staff_row(system1, "piano", 1, common::Instrument::kPiano, 0, false, skeleton::Clef::kBass, 0,
              false);
    staff_row(system1, "bass", 0, common::Instrument::kBass, -12, true, skeleton::Clef::kBass, 1,
              true); // G：目标行初始证据
    tab_row(system1, "bass", 0, common::Instrument::kBass, -12);
    skeleton.meta.systems.push_back(system1);

    skeleton::SystemLayout system2;
    system2.index = 2;
    staff_row(system2, "piano", 0, common::Instrument::kPiano, 0, false, skeleton::Clef::kBass, 0,
              false);
    staff_row(system2, "piano", 1, common::Instrument::kPiano, 0, false, skeleton::Clef::kBass, 0,
              false);
    staff_row(system2, "bass", 0, common::Instrument::kBass, -12, true, skeleton::Clef::kBass, 1,
              true);
    tab_row(system2, "bass", 0, common::Instrument::kBass, -12);
    skeleton.meta.systems.push_back(system2);

    crops = {make_crop(1), make_crop(2), make_crop(3)};
    crops[0].system = 1;
    crops[1].system = 1;
    crops[2].system = 2;
    fill_crop_rows(crops[0], system1);
    fill_crop_rows(crops[1], system1);
    fill_crop_rows(crops[2], system2);
    skeleton.measures = crops;
    return skeleton;
}

} // namespace

TEST_CASE("assemble T18B: 旧单轨路径生成 target-only canonical，投影与 key/clef 曲线不变",
          "[assemble][track][legacy]") {
    const skeleton::SkeletonResult skeleton = legacy_skeleton();
    const measure::MeasureResult measures = make_tab_measures({1, 2}, {{0, 2, 0, 0}, {2, 2, 2, 2}});
    const auto layout = assemble::assemble_layout(skeleton, measures, tempo_metadata());
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;

    // 旧目标投影保持：key/clef/beats 与以前一致。
    REQUIRE(document.measures.size() == 2);
    CHECK(document.measures[0].key_fifths == -2);
    CHECK(document.measures[0].clef == skeleton::Clef::kBass);
    CHECK(document.measures[1].key_fifths == 1);
    CHECK(document.measures[1].clef == skeleton::Clef::kUnknown);
    CHECK(document.header.string_count == 4);
    CHECK(document.header.tuning == std::vector<int>({28, 33, 38, 43}));

    // canonical target-only：目标 id/name/Bass/transpose/clef_transpose/program/调弦。
    REQUIRE(document.target.has_value());
    CHECK(document.target->track == "bass");
    CHECK(document.target->staff == 0);
    REQUIRE(document.tracks.size() == 1);
    const assemble::Track& track = document.tracks.front();
    CHECK(track.header.id == "bass");
    CHECK(track.header.name == "Bass");
    CHECK(track.header.instrument == common::Instrument::kBass);
    CHECK(track.header.transpose_semitones == -12);
    CHECK(track.header.string_count == 4);
    CHECK(track.header.tuning == std::vector<int>({28, 33, 38, 43}));
    CHECK(track.header.clef_transpose == -12);
    CHECK(track.header.program == 33);
    REQUIRE(track.staves.size() == 1);
    CHECK(track.staves[0].index == 0);
    CHECK(track.staves[0].clef == skeleton::Clef::kBass);
    CHECK(track.staves[0].key == (assemble::KeySignature{-2, true}));
    REQUIRE(track.staves[0].key_changes.size() == 1);
    CHECK(track.staves[0].key_changes[0].measure == 2);
    CHECK(track.staves[0].key_changes[0].fifths == 1);
    REQUIRE(track.staves[0].clef_changes.size() == 1);
    CHECK(track.staves[0].clef_changes[0].measure == 2);
    CHECK(track.staves[0].clef_changes[0].clef == skeleton::Clef::kUnknown);

    REQUIRE(track.measures.size() == 2);
    for (const assemble::TrackMeasure& measure : track.measures) {
        CHECK(measure.present);
        REQUIRE(measure.staves.size() == 1);
        REQUIRE(measure.staves[0].beats.size() == 4);
    }
    CHECK(track.measures[0].staves[0].key == (assemble::KeySignature{-2, true}));
    CHECK(track.measures[0].staves[0].clef == skeleton::Clef::kBass);
    CHECK(track.measures[1].staves[0].key == (assemble::KeySignature{1, true}));
    CHECK(track.measures[1].staves[0].clef == skeleton::Clef::kUnknown);

    // 写谱音高由 TAB 发声音高 - transpose 推出，拼写按该小节写谱调号：
    // sounding(1,2)=30 -> written=42；Bb 调拼 Gb2，G 调拼 F#2。
    const assemble::Note& first = track.measures[0].staves[0].beats[1].notes[0];
    CHECK(first.staff == 0);
    CHECK(first.string == 1);
    CHECK(first.fret == 2);
    CHECK(first.tab == (common::TabPosition{1, 2}));
    CHECK(first.written_pitch == (common::Pitch{common::PitchStep::kG, -1, 2, 42}));
    const assemble::Note& second = track.measures[1].staves[0].beats[0].notes[0];
    CHECK(second.tab == (common::TabPosition{1, 2}));
    CHECK(second.written_pitch == (common::Pitch{common::PitchStep::kF, 1, 2, 42}));
    // 投影 Note 同步补 canonical 字段（旧 writer 仍读 string/fret）。
    CHECK(document.measures[0].beats[1].notes[0].tab == (common::TabPosition{1, 2}));
    CHECK(document.measures[0].beats[1].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kG, -1, 2, 42}));

    const assemble::ScoreValidation validation = assemble::validate_score(document);
    CHECK(validation.errors.empty());
    CHECK(validation.warnings.empty());
    CHECK(validation.lossy_reasons.empty());

    // v2 JSON 往返保留 canonical 与投影一致。
    const auto parsed = assemble::from_json(assemble::to_json(document));
    REQUIRE(parsed.ok());
    CHECK(assemble::validate_score(parsed.value()).errors.empty());
    REQUIRE(parsed.value().tracks.size() == 1);
    CHECK(parsed.value().tracks[0].header.name == "Bass");
    CHECK(parsed.value().tracks[0].header.program == 33);
    CHECK(parsed.value().tracks[0].measures[1].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kF, 1, 2, 42}));
}

TEST_CASE("assemble T18B: 多行目标轨（非首轨）装配、非目标占位与缺席不重排",
          "[assemble][track][multi]") {
    std::vector<skeleton::MeasureCrop> crops;
    const skeleton::SkeletonResult skeleton = multi_row_skeleton(crops);
    const measure::MeasureResult measures =
        make_tab_measures({1, 2, 3}, {{0, 2, 0, 2}, {2, 0, 2, 0}, {2, 2, 0, 0}});
    const auto layout = assemble::assemble_layout(skeleton, measures, tempo_metadata());
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;

    // 轨道顺序按首次出现自上而下：vocal, piano, bass；目标不是首轨。
    REQUIRE(document.tracks.size() == 3);
    CHECK(document.tracks[0].header.id == "vocal");
    CHECK(document.tracks[1].header.id == "piano");
    CHECK(document.tracks[2].header.id == "bass");
    REQUIRE(document.target.has_value());
    CHECK(document.target->track == "bass");
    CHECK(document.target->staff == 0);

    // 非目标 header：name=TrackId，staff-only，无 program；transpose 已解析。
    const assemble::Track& vocal = document.tracks[0];
    CHECK(vocal.header.name == "vocal");
    CHECK(vocal.header.instrument == common::Instrument::kVocal);
    CHECK(vocal.header.transpose_semitones == 0);
    CHECK(vocal.header.string_count == 0);
    CHECK(vocal.header.tuning.empty());
    CHECK(vocal.header.clef_transpose == 0);
    CHECK_FALSE(vocal.header.program.has_value());
    REQUIRE(vocal.staves.size() == 1);
    CHECK(vocal.staves[0].key == (assemble::KeySignature{0, true}));
    const assemble::Track& piano = document.tracks[1];
    CHECK(piano.header.name == "piano");
    CHECK(piano.header.instrument == common::Instrument::kPiano);
    CHECK(piano.header.transpose_semitones == 0);
    REQUIRE(piano.staves.size() == 2);
    CHECK(piano.staves[1].index == 1);
    // piano 行 key_explicit=false → canonical key unknown(null)，不伪装 0。
    CHECK_FALSE(piano.staves[0].key.has_value());

    // 目标轨：目标行 key=G(+1) 而非全局 Ab(-4)；clef=目标行 bass 而非全局 unknown。
    const assemble::Track& bass = document.tracks[2];
    CHECK(bass.header.name == "Bass");
    CHECK(bass.header.instrument == common::Instrument::kBass);
    CHECK(bass.header.transpose_semitones == -12);
    CHECK(bass.header.program == 33);
    CHECK(bass.staves[0].key == (assemble::KeySignature{1, true}));
    CHECK(bass.staves[0].clef == skeleton::Clef::kBass);
    CHECK(document.measures[0].key_fifths == 1);
    CHECK(document.measures[0].clef == skeleton::Clef::kBass);
    REQUIRE(bass.measures.size() == 3);
    for (const assemble::TrackMeasure& measure : bass.measures) {
        CHECK(measure.present);
        REQUIRE(measure.staves.size() == 1);
        CHECK(measure.staves[0].key == (assemble::KeySignature{1, true}));
        CHECK(measure.staves[0].clef == skeleton::Clef::kBass);
        REQUIRE(measure.staves[0].beats.size() == 4);
    }
    // sounding(1,2)=30 -> written=42；G 调拼 F#2（若误用全局 Ab 会拼 Gb2）。
    CHECK(bass.measures[0].staves[0].beats[1].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kF, 1, 2, 42}));

    // 在场/缺席：vocal 在 system1 的 m1/m2 存在但空 beats（占位，不伪造休止/空拍），
    // system2 的 m3 缺席 present=false+空 staves；piano 全在场、两 staff 占位。
    REQUIRE(vocal.measures.size() == 3);
    CHECK(vocal.measures[0].present);
    CHECK(vocal.measures[1].present);
    CHECK_FALSE(vocal.measures[2].present);
    CHECK(vocal.measures[2].staves.empty());
    for (int index = 0; index < 2; ++index) {
        REQUIRE(vocal.measures[index].staves.size() == 1);
        CHECK(vocal.measures[index].staves[0].beats.empty());
    }
    REQUIRE(piano.measures.size() == 3);
    for (const assemble::TrackMeasure& measure : piano.measures) {
        CHECK(measure.present);
        REQUIRE(measure.staves.size() == 2);
        CHECK(measure.staves[0].beats.empty());
        CHECK(measure.staves[1].beats.empty());
    }
    // 全局小节号不因 vocal 缺席而重排。
    CHECK(document.measures[2].index == 3);
    CHECK(bass.measures[2].measure_index == 3);
    CHECK(vocal.measures[2].measure_index == 3);

    // 默认 target-only 校验：errors 空；非目标占位空 beats 不计入 target warnings/lossy。
    const assemble::ScoreValidation validation = assemble::validate_score(document);
    CHECK(validation.errors.empty());
    CHECK(validation.warnings.empty());
    CHECK(validation.lossy_reasons.empty());
    // 显式选 vocal：占位空小节才作为该轨 lossy/warning 暴露。
    const std::vector<common::TrackId> vocal_only{"vocal"};
    const assemble::ScoreValidation vocal_validation =
        assemble::validate_score(document, std::span<const common::TrackId>(vocal_only));
    CHECK(vocal_validation.errors.empty());
    CHECK_FALSE(vocal_validation.lossy_reasons.empty());
    CHECK(vocal_validation.lossy_reasons.front().code == "empty_measure");
    CHECK(vocal_validation.warnings.front().find("track 'vocal' staff 0: measure 1") !=
          std::string::npos);

    // v2 往返。
    const auto parsed = assemble::from_json(assemble::to_json(document));
    REQUIRE(parsed.ok());
    CHECK(assemble::validate_score(parsed.value()).errors.empty());
    REQUIRE(parsed.value().tracks.size() == 3);
    CHECK_FALSE(parsed.value().tracks[0].measures[2].present);
    CHECK(parsed.value().tracks[1].staves.size() == 2);
    CHECK(parsed.value().tracks[2].measures[0].staves[0].beats[1].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kF, 1, 2, 42}));
}

TEST_CASE("assemble T18B: 目标轨在系统缺席硬错误；target-only 校验与旧路径等价",
          "[assemble][track][multi][error]") {
    SECTION("目标轨在 system 缺席") {
        std::vector<skeleton::MeasureCrop> crops;
        skeleton::SkeletonResult skeleton = multi_row_skeleton(crops);
        // 删除 system2 的 bass staff 行（保留 piano/tab）；目标缺席 → E_WRITE。
        auto& rows = skeleton.meta.systems[1].rows;
        rows.erase(std::remove_if(rows.begin(), rows.end(),
                                  [](const skeleton::SystemRow& row) {
                                      return row.kind == skeleton::RowKind::kStaff &&
                                             row.track == "bass";
                                  }),
                   rows.end());
        skeleton.measures[2].rows.clear();
        fill_crop_rows(skeleton.measures[2], skeleton.meta.systems[1]);
        const measure::MeasureResult measures =
            make_tab_measures({1, 2, 3}, {{0, 2, 0, 2}, {2, 0, 2, 0}, {2, 2, 0, 0}});
        const auto layout = assemble::assemble_layout(skeleton, measures, tempo_metadata());
        REQUIRE_FALSE(layout.ok());
        CHECK(layout.error().code == common::ErrorCode::kWriteFailed);
        CHECK(layout.error().message.find("缺席") != std::string::npos);
    }
    SECTION("旧单轨装配后 canonical target-only 校验与 legacy 校验一致") {
        skeleton::SkeletonResult skeleton = make_skeleton_with_crops({make_crop(1)});
        skeleton.meta.clef = skeleton::Clef::kBass;
        const measure::MeasureResult measures = make_tab_measures({1}, {{0, 2, 0, 2}});
        const auto layout = assemble::assemble_layout(skeleton, measures, tempo_metadata());
        REQUIRE(layout.ok());
        const assemble::ScoreDocument& document = layout.value().document;
        assemble::ScoreDocument legacy = document;
        legacy.tracks.clear();
        legacy.target.reset();
        const assemble::ScoreValidation canonical = assemble::validate_score(document);
        const assemble::ScoreValidation old = assemble::validate_score(legacy);
        CHECK(canonical.errors == old.errors);
        CHECK(canonical.warnings == old.warnings);
        CHECK(canonical.incomplete_beats == old.incomplete_beats);
        REQUIRE(canonical.lossy_reasons.size() == old.lossy_reasons.size());
        for (std::size_t index = 0; index < canonical.lossy_reasons.size(); ++index) {
            CHECK(canonical.lossy_reasons[index].code == old.lossy_reasons[index].code);
            CHECK(canonical.lossy_reasons[index].message == old.lossy_reasons[index].message);
        }
    }
}

TEST_CASE("assemble T18B: 目标 TAB/谱面音高不一致记 warning 且不 lossy（TAB 为准）",
          "[assemble][track][pitch]") {
    // 合成 staff 符头（bass 谱表最下线 G2 的线位=4）+ TAB 列：让两者发声音高不同。
    skeleton::MeasureCrop crop = make_crop(1);
    crop.image.width = 400;
    skeleton::SkeletonResult skeleton = make_skeleton_with_crops({crop});
    skeleton.meta.clef = skeleton::Clef::kBass;
    measure::MeasureResult measures = make_tab_measures({1}, {{0, 0, 0, 0}});
    measure::StaffSymbols symbols;
    symbols.index = 1;
    for (int head = 0; head < 4; ++head) {
        measure::NoteHead notehead;
        // make_tab_measures 的 x_ratio=0.2/0.4/0.6/0.8，宽 400 → 页面 x=80/160/240/320。
        notehead.cx = 80.0f + static_cast<float>(head) * 80.0f;
        notehead.cy = 86.0f;
        notehead.box = common::Rect{static_cast<int>(notehead.cx) - 10, 80, 20, 12};
        notehead.fill = measure::NoteHeadFill::kFilled;
        notehead.line_index = 4; // bass 最下线 G2 = sounding 43（-12 后）→ 与 TAB E1(28) 不同
        notehead.position = measure::NoteHeadPosition::kOnLine;
        symbols.noteheads.push_back(notehead);
        measure::Stem stem;
        stem.x = notehead.cx + 10.0f;
        stem.beam_layers = 0;
        stem.flag_hooks = 0;
        stem.notehead_indices = {head};
        symbols.stems.push_back(stem);
    }
    const std::vector<measure::StaffSymbols> staff_symbols{symbols};
    const auto layout =
        assemble::assemble_layout(skeleton, measures, tempo_metadata(), staff_symbols);
    REQUIRE(layout.ok());
    bool has_mismatch = false;
    for (const std::string& warning : layout.value().warnings) {
        if (warning.find("TAB 发声音高与谱面音高不一致") != std::string::npos) {
            has_mismatch = true;
        }
    }
    CHECK(has_mismatch);
    CHECK_FALSE(aiaomr::test_support::has_lossy_code(layout.value(), "pitch_mismatch"));
    const assemble::ScoreValidation validation = assemble::validate_score(layout.value().document);
    CHECK(validation.errors.empty());
}
