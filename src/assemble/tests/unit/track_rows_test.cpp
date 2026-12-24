// assemble T18B-Consumer：T17 per-row StaffRowSymbols → 非目标轨 StaffMeasure beats/slurs/
// 写谱 pitch；目标链不变；缺席/占位语义不变。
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

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;

namespace {

measure::StaffSymbols make_heads(int index, const std::vector<int>& lines) {
    measure::StaffSymbols symbols;
    symbols.index = index;
    for (std::size_t head = 0; head < lines.size(); ++head) {
        measure::NoteHead notehead;
        notehead.cx = 40.0f + static_cast<float>(head) * 60.0f;
        notehead.cy = 86.0f;
        notehead.box = common::Rect{static_cast<int>(notehead.cx) - 10, 80, 20, 12};
        notehead.fill = measure::NoteHeadFill::kFilled;
        notehead.line_index = lines[head];
        notehead.space_index = -1;
        notehead.position = measure::NoteHeadPosition::kOnLine;
        symbols.noteheads.push_back(notehead);
        measure::Stem stem;
        stem.x = notehead.cx + 10.0f;
        stem.beam_layers = 0;
        stem.flag_hooks = 0;
        stem.notehead_indices = {static_cast<int>(head)};
        symbols.stems.push_back(stem);
    }
    return symbols;
}

measure::RestData make_whole_rest(int index) {
    measure::RestData rests;
    rests.index = index;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kWhole;
    rest.full_bar = true;
    rest.box = common::Rect{0, 0, 10, 10};
    rests.rests.push_back(rest);
    return rests;
}

measure::StaffRowSymbols row_base(int cell, int row_index, const common::TrackId& track, int staff,
                                  common::Instrument instrument, int transpose, skeleton::Clef clef,
                                  int key_fifths, bool key_explicit, bool target) {
    measure::StaffRowSymbols row;
    row.index = cell;
    row.row_index = row_index;
    row.staff = staff;
    row.track = track;
    row.instrument = instrument;
    row.transpose_semitones = transpose;
    row.clef = clef;
    row.key_fifths = key_fifths;
    row.key_explicit = key_explicit;
    row.target = target;
    row.symbols.index = cell;
    return row;
}

skeleton::SystemRow staff_row(skeleton::SystemRow row, const common::TrackId& track, int staff,
                              common::Instrument instrument, int transpose, bool target,
                              skeleton::Clef clef, int key_fifths, bool key_explicit) {
    row.kind = skeleton::RowKind::kStaff;
    row.track = track;
    row.staff = staff;
    row.instrument = instrument;
    row.transpose_semitones = transpose;
    row.target = target;
    row.clef = clef;
    row.clef_explicit = clef != skeleton::Clef::kUnknown;
    row.key_fifths = key_fifths;
    row.key_explicit = key_explicit;
    return row;
}

skeleton::SystemRow tab_row(const common::TrackId& track, int staff, int transpose) {
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kTab;
    row.track = track;
    row.staff = staff;
    row.instrument = common::Instrument::kBass;
    row.transpose_semitones = transpose;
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

measure::MeasureResult make_target_measures() {
    measure::MeasureResult result;
    const std::vector<std::vector<int>> frets = {{0, 2, 0, 2}, {2, 0, 2, 0}, {2, 2, 0, 0}};
    for (std::size_t cell = 0; cell < frets.size(); ++cell) {
        measure::MeasureCell entry;
        measure::MeasureData data;
        data.index = static_cast<int>(cell) + 1;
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

assemble::WriterMetadata metadata() {
    assemble::WriterMetadata value;
    value.title = "Rows";
    value.artist = "AIAOMR";
    value.tempo = 120;
    return value;
}

// system1: vocal + piano(2 staff) + bass + TAB；system2: piano(2 staff) + bass + TAB（vocal
// 缺席）。
skeleton::SkeletonResult skeleton_fixture() {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.target_track = "bass";
    skeleton.meta.target_staff = 0;
    skeleton.meta.clef = skeleton::Clef::kUnknown;
    skeleton.meta.key = skeleton::KeySignature{1, -4, true}; // global Ab：不得用于 non-target
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    skeleton::SystemLayout system1;
    system1.index = 1;
    system1.rows.push_back(staff_row({}, "vocal", 0, common::Instrument::kVocal, 0, false,
                                     skeleton::Clef::kBass, 0, true));
    system1.rows.push_back(staff_row({}, "piano", 0, common::Instrument::kPiano, 0, false,
                                     skeleton::Clef::kBass, 0, false));
    system1.rows.push_back(staff_row({}, "piano", 1, common::Instrument::kPiano, 0, false,
                                     skeleton::Clef::kBass, 0, false));
    system1.rows.push_back(staff_row({}, "bass", 0, common::Instrument::kBass, -12, true,
                                     skeleton::Clef::kBass, 1, true));
    system1.rows.push_back(tab_row("bass", 0, -12));
    skeleton.meta.systems.push_back(system1);
    skeleton::SystemLayout system2;
    system2.index = 2;
    system2.rows.push_back(staff_row({}, "piano", 0, common::Instrument::kPiano, 0, false,
                                     skeleton::Clef::kBass, 0, false));
    system2.rows.push_back(staff_row({}, "piano", 1, common::Instrument::kPiano, 0, false,
                                     skeleton::Clef::kBass, 0, false));
    system2.rows.push_back(staff_row({}, "bass", 0, common::Instrument::kBass, -12, true,
                                     skeleton::Clef::kBass, 1, true));
    system2.rows.push_back(tab_row("bass", 0, -12));
    skeleton.meta.systems.push_back(system2);

    for (int index = 1; index <= 3; ++index) {
        skeleton::MeasureCrop crop;
        crop.index = index;
        crop.system = index <= 2 ? 1 : 2;
        crop.time_beats = 4;
        crop.time_beat_type = 4;
        crop.multi_rest_count = 1;
        fill_crop_rows(crop, index <= 2 ? system1 : system2);
        skeleton.measures.push_back(std::move(crop));
    }
    return skeleton;
}

} // namespace

TEST_CASE("assemble T18B-Consumer: 非目标 staff-only 轨生成 beats/pitch/rest，目标链不变",
          "[assemble][track][rows]") {
    const skeleton::SkeletonResult skeleton = skeleton_fixture();
    const measure::MeasureResult measures = make_target_measures();
    std::vector<measure::StaffRowSymbols> rows;

    // cell 1：vocal 4 个四分音符（bass 谱表线位 4/3/2/1 = G2/B2/D3/F3）；piano 两 staff 各
    // 4 个音；bass target 行（应被忽略）。piano key_explicit=false → key 保持 unknown。
    {
        auto vocal = row_base(1, 0, "vocal", 0, common::Instrument::kVocal, 0,
                              skeleton::Clef::kBass, 0, true, false);
        vocal.symbols = make_heads(1, {4, 3, 2, 1});
        rows.push_back(std::move(vocal));
        auto piano0 = row_base(1, 1, "piano", 0, common::Instrument::kPiano, 0,
                               skeleton::Clef::kBass, 0, false, false);
        piano0.symbols = make_heads(1, {4, 3, 4, 3});
        rows.push_back(std::move(piano0));
        auto piano1 = row_base(1, 2, "piano", 1, common::Instrument::kPiano, 0,
                               skeleton::Clef::kBass, 0, false, false);
        piano1.symbols = make_heads(1, {4, 3, 2, 1});
        rows.push_back(std::move(piano1));
        auto bass = row_base(1, 3, "bass", 0, common::Instrument::kBass, -12, skeleton::Clef::kBass,
                             1, true, true);
        rows.push_back(std::move(bass));
    }
    // cell 2：vocal/piano 整小节休止（rests crop.image 帧）；bass target 行忽略。
    {
        auto vocal = row_base(2, 0, "vocal", 0, common::Instrument::kVocal, 0,
                              skeleton::Clef::kBass, 0, true, false);
        vocal.rests = make_whole_rest(2);
        rows.push_back(std::move(vocal));
        auto piano0 = row_base(2, 1, "piano", 0, common::Instrument::kPiano, 0,
                               skeleton::Clef::kBass, 0, false, false);
        piano0.rests = make_whole_rest(2);
        rows.push_back(std::move(piano0));
        auto piano1 = row_base(2, 2, "piano", 1, common::Instrument::kPiano, 0,
                               skeleton::Clef::kBass, 0, false, false);
        piano1.rests = make_whole_rest(2);
        rows.push_back(std::move(piano1));
        auto bass = row_base(2, 3, "bass", 0, common::Instrument::kBass, -12, skeleton::Clef::kBass,
                             1, true, true);
        rows.push_back(std::move(bass));
    }
    // cell 3（system2）：piano 两 staff 有音符；vocal 缺席（无 row）；bass target 行忽略。
    {
        auto piano0 = row_base(3, 0, "piano", 0, common::Instrument::kPiano, 0,
                               skeleton::Clef::kBass, 0, false, false);
        piano0.symbols = make_heads(3, {4, 3, 2, 1});
        rows.push_back(std::move(piano0));
        auto piano1 = row_base(3, 1, "piano", 1, common::Instrument::kPiano, 0,
                               skeleton::Clef::kBass, 0, false, false);
        piano1.symbols = make_heads(3, {4, 3, 2, 1});
        rows.push_back(std::move(piano1));
        auto bass = row_base(3, 2, "bass", 0, common::Instrument::kBass, -12, skeleton::Clef::kBass,
                             1, true, true);
        rows.push_back(std::move(bass));
    }

    const auto layout = assemble::assemble_layout(skeleton, measures, metadata(), {}, rows);
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;
    REQUIRE(document.tracks.size() == 3);
    CHECK(document.tracks[0].header.id == "vocal");
    CHECK(document.tracks[1].header.id == "piano");
    CHECK(document.tracks[2].header.id == "bass");

    // vocal：m1 四个 staff-only 音（written G2/B2/D3/F3），m2 整小节休止，m3 缺席。
    const assemble::Track& vocal = document.tracks[0];
    REQUIRE(vocal.measures.size() == 3);
    CHECK(vocal.measures[0].present);
    REQUIRE(vocal.measures[0].staves.size() == 1);
    REQUIRE(vocal.measures[0].staves[0].beats.size() == 4);
    CHECK(vocal.measures[0].staves[0].key == (assemble::KeySignature{0, true}));
    const std::vector<int> expected_lines = {43, 47, 50, 53};
    for (std::size_t beat = 0; beat < 4; ++beat) {
        const assemble::Beat& content = vocal.measures[0].staves[0].beats[beat];
        REQUIRE(content.notes.size() == 1);
        const assemble::Note& note = content.notes[0];
        CHECK(note.staff == 0);
        CHECK_FALSE(note.tab.has_value());
        CHECK(note.string == 0);
        CHECK(note.fret == 0);
        CHECK(note.kind == assemble::NoteKind::kNormal);
        REQUIRE(note.written_pitch.has_value());
        CHECK(note.written_pitch->midi == expected_lines[beat]);
    }
    CHECK(vocal.measures[0].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kG, 0, 2, 43}));
    CHECK(vocal.measures[0].staves[0].beats[1].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kB, 0, 2, 47}));
    CHECK(vocal.measures[1].present);
    REQUIRE(vocal.measures[1].staves[0].beats.size() == 1);
    CHECK(vocal.measures[1].staves[0].beats[0].kind == assemble::BeatKind::kRest);
    CHECK(vocal.measures[2].present == false);
    CHECK(vocal.measures[2].staves.empty());

    // piano：双 staff 都从各自行生成 beats；key_explicit=false → key 保持 null（不伪装 0）。
    const assemble::Track& piano = document.tracks[1];
    CHECK_FALSE(piano.staves[0].key.has_value());
    CHECK_FALSE(piano.measures[0].staves[0].key.has_value());
    for (const assemble::TrackMeasure& measure : piano.measures) {
        CHECK(measure.present);
        REQUIRE(measure.staves.size() == 2);
    }
    REQUIRE(piano.measures[0].staves[0].beats.size() == 4);
    REQUIRE(piano.measures[0].staves[1].beats.size() == 4);
    REQUIRE(piano.measures[2].staves[0].beats.size() == 4);
    REQUIRE(piano.measures[2].staves[1].beats.size() == 4);
    CHECK(piano.measures[0].staves[0].beats[0].notes[0].written_pitch->midi == 43);
    CHECK(piano.measures[0].staves[1].beats[0].notes[0].written_pitch->midi == 43);
    CHECK(piano.measures[0].staves[1].beats[0].notes[0].staff == 1);
    CHECK(piano.measures[1].staves[0].beats[0].kind == assemble::BeatKind::kRest);
    CHECK(piano.measures[1].staves[1].beats[0].kind == assemble::BeatKind::kRest);
    CHECK(piano.measures[2].staves[1].beats[3].notes[0].written_pitch->midi == 53);

    // 目标轨内容仍来自 TAB 目标链（target row 空 symbols 不覆盖），4 拍 + TAB/written pitch。
    const assemble::Track& bass = document.tracks[2];
    for (const assemble::TrackMeasure& measure : bass.measures) {
        CHECK(measure.present);
        REQUIRE(measure.staves[0].beats.size() == 4);
    }
    const assemble::Note& target_note = bass.measures[0].staves[0].beats[1].notes[0];
    CHECK(target_note.tab == (common::TabPosition{1, 2}));
    CHECK(target_note.written_pitch == (common::Pitch{common::PitchStep::kF, 1, 2, 42}));
    // 目标投影与 T18B 一致。
    CHECK(document.measures[0].key_fifths == 1);
    CHECK(document.measures[0].beats.size() == 4);

    // target-only 默认校验：errors 全轨结构/内容为空；目标 warnings/lossy 仍为空。
    const assemble::ScoreValidation target_validation = assemble::validate_score(document);
    CHECK(target_validation.errors.empty());
    CHECK(target_validation.warnings.empty());
    CHECK(target_validation.lossy_reasons.empty());
    // 选中非目标轨：beats 已填，无 empty_measure/不完整 beat。
    const std::vector<common::TrackId> all{"vocal", "piano", "bass"};
    const assemble::ScoreValidation all_validation =
        assemble::validate_score(document, std::span<const common::TrackId>(all));
    CHECK(all_validation.errors.empty());
    CHECK(all_validation.lossy_reasons.empty());
    const std::vector<common::TrackId> vocal_only{"vocal"};
    const assemble::ScoreValidation vocal_validation =
        assemble::validate_score(document, std::span<const common::TrackId>(vocal_only));
    CHECK(vocal_validation.errors.empty());
    CHECK(vocal_validation.lossy_reasons.empty());

    // v2 往返保留 staff-only notes（tab 缺省）。
    const auto parsed = assemble::from_json(assemble::to_json(document));
    REQUIRE(parsed.ok());
    CHECK(assemble::validate_score(parsed.value()).errors.empty());
    const assemble::Note& roundtrip_note =
        parsed.value().tracks[0].measures[0].staves[0].beats[1].notes[0];
    CHECK_FALSE(roundtrip_note.tab.has_value());
    CHECK(roundtrip_note.written_pitch == (common::Pitch{common::PitchStep::kB, 0, 2, 47}));
}

TEST_CASE("assemble T18B-Consumer: 非目标行跨小节 tie 与 slur 按写谱音高",
          "[assemble][track][rows][tie][slur]") {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.target_track = "bass";
    skeleton.meta.target_staff = 0;
    skeleton.meta.clef = skeleton::Clef::kBass;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    skeleton::SystemLayout system;
    system.index = 1;
    system.rows.push_back(staff_row({}, "vocal", 0, common::Instrument::kVocal, 0, false,
                                    skeleton::Clef::kBass, 0, true));
    system.rows.push_back(staff_row({}, "bass", 0, common::Instrument::kBass, -12, true,
                                    skeleton::Clef::kBass, 0, true));
    system.rows.push_back(tab_row("bass", 0, -12));
    skeleton.meta.systems.push_back(system);
    for (int index = 1; index <= 2; ++index) {
        skeleton::MeasureCrop crop;
        crop.index = index;
        crop.system = 1;
        crop.time_beats = 4;
        crop.time_beat_type = 4;
        crop.multi_rest_count = 1;
        fill_crop_rows(crop, system);
        skeleton.measures.push_back(std::move(crop));
    }
    measure::MeasureResult measures;
    for (int index = 1; index <= 2; ++index) {
        measure::MeasureCell entry;
        measure::MeasureData data;
        data.index = index;
        data.time_beats = 4;
        data.time_beat_type = 4;
        for (int column = 0; column < 4; ++column) {
            measure::TabColumn tab_column;
            tab_column.x_ratio = 0.2f + static_cast<float>(column) * 0.2f;
            measure::TabNote note;
            note.string = 1;
            note.fret = 0;
            tab_column.notes.push_back(note);
            data.columns.push_back(std::move(tab_column));
        }
        entry.measure = std::move(data);
        measures.cells.push_back(std::move(entry));
    }
    std::vector<measure::StaffRowSymbols> rows;
    {
        auto vocal = row_base(1, 0, "vocal", 0, common::Instrument::kVocal, 0,
                              skeleton::Clef::kBass, 0, true, false);
        // 线位 4(G2) → 3(B2) → 4 → 4；slur 0→1 = hammer-on（后音更高）。
        vocal.symbols = make_heads(1, {4, 3, 4, 4});
        measure::ConnectorMark slur;
        slur.kind = "slur";
        slur.from_head = 0;
        slur.to_head = 1;
        vocal.symbols.connectors.push_back(slur);
        rows.push_back(std::move(vocal));
        rows.push_back(row_base(1, 1, "bass", 0, common::Instrument::kBass, -12,
                                skeleton::Clef::kBass, 0, true, true));
    }
    {
        auto vocal = row_base(2, 0, "vocal", 0, common::Instrument::kVocal, 0,
                              skeleton::Clef::kBass, 0, true, false);
        vocal.symbols = make_heads(2, {4, 4, 4, 4});
        // 跨小节 tie：右小节第一个 head 连入（from_head=-1，由 T17 跨小节补检写回）。
        measure::ConnectorMark tie;
        tie.kind = "tie";
        tie.from_head = -1;
        tie.to_head = 0;
        vocal.symbols.connectors.push_back(tie);
        rows.push_back(std::move(vocal));
        rows.push_back(row_base(2, 1, "bass", 0, common::Instrument::kBass, -12,
                                skeleton::Clef::kBass, 0, true, true));
    }
    const auto layout = assemble::assemble_layout(skeleton, measures, metadata(), {}, rows);
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;
    const assemble::Track& vocal = document.tracks[0];
    REQUIRE(vocal.measures.size() == 2);
    // slur：crop1 beat0 → beat1，hammerOn（G2→B2）。
    REQUIRE(vocal.measures[0].staves[0].slurs.size() == 1);
    CHECK(vocal.measures[0].staves[0].slurs[0].from_beat == 0);
    CHECK(vocal.measures[0].staves[0].slurs[0].to_beat == 1);
    CHECK(vocal.measures[0].staves[0].slurs[0].kind == assemble::SlurKind::kHammerOn);
    // tie：crop2 beat0 接 crop1 末拍同写谱音高（G2）。
    const assemble::Beat& tied = vocal.measures[1].staves[0].beats[0];
    REQUIRE(tied.notes.size() == 1);
    CHECK(tied.notes[0].kind == assemble::NoteKind::kTie);
    CHECK(tied.notes[0].written_pitch == (common::Pitch{common::PitchStep::kG, 0, 2, 43}));
    CHECK(vocal.measures[1].staves[0].beats[1].notes[0].kind == assemble::NoteKind::kNormal);
    // 选中 vocal 校验：tie/slur 合法、无 lossy。
    const std::vector<common::TrackId> vocal_only{"vocal"};
    const assemble::ScoreValidation validation =
        assemble::validate_score(document, std::span<const common::TrackId>(vocal_only));
    CHECK(validation.errors.empty());
    CHECK(validation.lossy_reasons.empty());
    CHECK(assemble::validate_score(document).errors.empty());
}

TEST_CASE("assemble T18B-Consumer: 非目标行 symbols 用该行 local_box 对齐 rest（row-local 帧）",
          "[assemble][track][rows][frame]") {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.target_track = "bass";
    skeleton.meta.target_staff = 0;
    skeleton.meta.clef = skeleton::Clef::kBass;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    skeleton::SystemLayout system;
    system.index = 1;
    system.rows.push_back(staff_row({}, "vocal", 0, common::Instrument::kVocal, 0, false,
                                    skeleton::Clef::kBass, 0, true));
    system.rows.push_back(staff_row({}, "bass", 0, common::Instrument::kBass, -12, true,
                                    skeleton::Clef::kBass, 0, true));
    system.rows.push_back(tab_row("bass", 0, -12));
    skeleton.meta.systems.push_back(system);
    skeleton::MeasureCrop crop;
    crop.index = 1;
    crop.system = 1;
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    crop.multi_rest_count = 1;
    fill_crop_rows(crop, system);
    // 非目标行 row-local 起点 x=100；rest 在 crop.image 帧 x=50（页面 x=55）。
    // 若不按 row.local_box 映射，符号会落在 x=40..160 并被错序成 note/rest/note/note。
    crop.rows[0].local_box = common::Rect{100, 0, 300, 50};
    skeleton.measures.push_back(crop);
    measure::MeasureResult measures;
    {
        measure::MeasureCell entry;
        measure::MeasureData data;
        data.index = 1;
        data.time_beats = 4;
        data.time_beat_type = 4;
        for (int column = 0; column < 4; ++column) {
            measure::TabColumn tab_column;
            tab_column.x_ratio = 0.2f + static_cast<float>(column) * 0.2f;
            measure::TabNote note;
            note.string = 1;
            note.fret = 0;
            tab_column.notes.push_back(note);
            data.columns.push_back(std::move(tab_column));
        }
        entry.measure = std::move(data);
        measures.cells.push_back(std::move(entry));
    }
    std::vector<measure::StaffRowSymbols> rows;
    {
        auto vocal = row_base(1, 0, "vocal", 0, common::Instrument::kVocal, 0,
                              skeleton::Clef::kBass, 0, true, false);
        vocal.symbols = make_heads(1, {4, 3, 2}); // 3 个四分音（row-local x=40/100/160）
        measure::RestData rests;
        rests.index = 1;
        measure::StaffRest rest;
        rest.kind = measure::RestKind::kQuarter;
        rest.full_bar = false;
        rest.box = common::Rect{50, 0, 10, 10}; // crop.image 帧 → 页面 x=55
        rests.rests.push_back(rest);
        vocal.rests = std::move(rests);
        rows.push_back(std::move(vocal));
        rows.push_back(row_base(1, 1, "bass", 0, common::Instrument::kBass, -12,
                                skeleton::Clef::kBass, 0, true, true));
    }
    const auto layout = assemble::assemble_layout(skeleton, measures, metadata(), {}, rows);
    REQUIRE(layout.ok());
    const assemble::Track& vocal = layout.value().document.tracks[0];
    REQUIRE(vocal.measures[0].staves[0].beats.size() == 4);
    // 页面 x：rest=55 在最前 → beat0 rest；随后 G2/B2/D3。
    CHECK(vocal.measures[0].staves[0].beats[0].kind == assemble::BeatKind::kRest);
    CHECK(vocal.measures[0].staves[0].beats[1].notes[0].written_pitch->midi == 43);
    CHECK(vocal.measures[0].staves[0].beats[2].notes[0].written_pitch->midi == 47);
    CHECK(vocal.measures[0].staves[0].beats[3].notes[0].written_pitch->midi == 50);
    const std::vector<common::TrackId> vocal_only{"vocal"};
    const assemble::ScoreValidation validation = assemble::validate_score(
        layout.value().document, std::span<const common::TrackId>(vocal_only));
    CHECK(validation.errors.empty());
    CHECK(validation.lossy_reasons.empty());
}

TEST_CASE("assemble T23: 目标/非目标轨逐格生效 clef/key（含 unknown→已知、变化曲线）",
          "[assemble][track][rows][t23]") {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.target_track = "bass";
    skeleton.meta.target_staff = 0;
    skeleton.meta.clef = skeleton::Clef::kUnknown;
    skeleton.meta.key.reset();
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    skeleton::SystemLayout system1;
    system1.index = 1;
    system1.rows.push_back(staff_row({}, "vocal", 0, common::Instrument::kVocal, 0, false,
                                     skeleton::Clef::kUnknown, 0, false));
    system1.rows.push_back(staff_row({}, "piano", 0, common::Instrument::kPiano, 0, false,
                                     skeleton::Clef::kTreble, 2, true));
    system1.rows.push_back(staff_row({}, "bass", 0, common::Instrument::kBass, -12, true,
                                     skeleton::Clef::kUnknown, 0, false));
    system1.rows.push_back(tab_row("bass", 0, -12));
    skeleton.meta.systems.push_back(system1);
    skeleton::SystemLayout system2;
    system2.index = 2;
    system2.rows.push_back(staff_row({}, "piano", 0, common::Instrument::kPiano, 0, false,
                                     skeleton::Clef::kBass, 0, true));
    system2.rows.push_back(staff_row({}, "bass", 0, common::Instrument::kBass, -12, true,
                                     skeleton::Clef::kTreble, -2, true));
    system2.rows.push_back(tab_row("bass", 0, -12));
    skeleton.meta.systems.push_back(system2);
    for (int index = 1; index <= 3; ++index) {
        skeleton::MeasureCrop crop;
        crop.index = index;
        crop.system = index <= 2 ? 1 : 2;
        crop.time_beats = 4;
        crop.time_beat_type = 4;
        crop.multi_rest_count = 1;
        fill_crop_rows(crop, index <= 2 ? system1 : system2);
        skeleton.measures.push_back(crop);
    }
    // T23 MeasureRow effective 逐显示格：m2 已是 vocal bass/0、piano bass/-2、target bass/0。
    for (skeleton::MeasureRow& row : skeleton.measures[1].rows) {
        if (row.kind != skeleton::RowKind::kStaff) {
            continue;
        }
        if (row.track == "vocal") {
            row.clef = skeleton::Clef::kBass;
            row.key_fifths = 0;
            row.key_explicit = true;
        } else if (row.track == "piano") {
            row.clef = skeleton::Clef::kBass;
            row.key_fifths = -2;
            row.key_explicit = true;
        } else if (row.track == "bass") {
            row.clef = skeleton::Clef::kBass;
            row.key_fifths = 0;
            row.key_explicit = true;
        }
    }
    std::vector<measure::StaffRowSymbols> rows;
    {
        auto vocal = row_base(1, 0, "vocal", 0, common::Instrument::kVocal, 0,
                              skeleton::Clef::kUnknown, 0, false, false);
        vocal.rests = make_whole_rest(1); // clef unknown 的格只放休止，不猜音高
        rows.push_back(std::move(vocal));
        auto piano = row_base(1, 1, "piano", 0, common::Instrument::kPiano, 0,
                              skeleton::Clef::kTreble, 2, true, false);
        piano.symbols = make_heads(1, {3, 3, 3, 3}); // treble line3 = G4 (67)
        rows.push_back(std::move(piano));
        rows.push_back(row_base(1, 2, "bass", 0, common::Instrument::kBass, -12,
                                skeleton::Clef::kUnknown, 0, false, true));
    }
    {
        auto vocal = row_base(2, 0, "vocal", 0, common::Instrument::kVocal, 0,
                              skeleton::Clef::kBass, 0, true, false);
        vocal.symbols = make_heads(2, {4, 4, 4, 4}); // bass line4 = G2 (43)
        rows.push_back(std::move(vocal));
        auto piano = row_base(2, 1, "piano", 0, common::Instrument::kPiano, 0,
                              skeleton::Clef::kBass, -2, true, false);
        piano.symbols = make_heads(2, {3, 3, 3, 3}); // bass line3 = B2; Bb key -> Bb2 (47)
        rows.push_back(std::move(piano));
        rows.push_back(row_base(2, 2, "bass", 0, common::Instrument::kBass, -12,
                                skeleton::Clef::kBass, 0, true, true));
    }
    {
        auto piano = row_base(3, 0, "piano", 0, common::Instrument::kPiano, 0,
                              skeleton::Clef::kBass, 0, true, false);
        piano.symbols = make_heads(3, {3, 3, 3, 3}); // B2 (47)
        rows.push_back(std::move(piano));
        rows.push_back(row_base(3, 1, "bass", 0, common::Instrument::kBass, -12,
                                skeleton::Clef::kTreble, -2, true, true));
    }
    const measure::MeasureResult measures = make_target_measures();
    const auto layout = assemble::assemble_layout(skeleton, measures, metadata(), {}, rows);
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;
    REQUIRE(document.tracks.size() == 3);
    const assemble::Track& vocal = document.tracks[0];
    const assemble::Track& piano = document.tracks[1];
    const assemble::Track& bass = document.tracks[2];

    // vocal：m1 unknown → m2 bass/0（unknown→已知在 m2 记 change）；m3 缺席。
    CHECK(vocal.staves[0].clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(vocal.staves[0].key.has_value());
    REQUIRE(vocal.staves[0].clef_changes.size() == 1);
    CHECK(vocal.staves[0].clef_changes[0].measure == 2);
    CHECK(vocal.staves[0].clef_changes[0].clef == skeleton::Clef::kBass);
    REQUIRE(vocal.staves[0].key_changes.size() == 1);
    CHECK(vocal.staves[0].key_changes[0].measure == 2);
    CHECK(vocal.staves[0].key_changes[0].fifths == 0);
    CHECK(vocal.measures[0].staves[0].clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(vocal.measures[0].staves[0].key.has_value());
    CHECK(vocal.measures[0].staves[0].beats[0].kind == assemble::BeatKind::kRest);
    CHECK(vocal.measures[1].staves[0].clef == skeleton::Clef::kBass);
    CHECK(vocal.measures[1].staves[0].key == (assemble::KeySignature{0, true}));
    CHECK(vocal.measures[1].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kG, 0, 2, 43}));

    // piano：m1 treble/2 → m2 bass/-2 → m3 bass/0；written pitch 按该格 effective key 拼写。
    CHECK(piano.staves[0].clef == skeleton::Clef::kTreble);
    CHECK(piano.staves[0].key == (assemble::KeySignature{2, true}));
    REQUIRE(piano.staves[0].clef_changes.size() == 1);
    CHECK(piano.staves[0].clef_changes[0].measure == 2);
    CHECK(piano.staves[0].clef_changes[0].clef == skeleton::Clef::kBass);
    REQUIRE(piano.staves[0].key_changes.size() == 2);
    CHECK(piano.staves[0].key_changes[0].measure == 2);
    CHECK(piano.staves[0].key_changes[0].fifths == -2);
    CHECK(piano.staves[0].key_changes[1].measure == 3);
    CHECK(piano.staves[0].key_changes[1].fifths == 0);
    CHECK(piano.measures[0].staves[0].clef == skeleton::Clef::kTreble);
    CHECK(piano.measures[0].staves[0].key == (assemble::KeySignature{2, true}));
    CHECK(piano.measures[1].staves[0].key == (assemble::KeySignature{-2, true}));
    CHECK(piano.measures[2].staves[0].key == (assemble::KeySignature{0, true}));
    CHECK(piano.measures[0].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kG, 0, 4, 67}));
    CHECK(piano.measures[1].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kB, -1, 2, 46}));
    CHECK(piano.measures[2].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kB, 0, 2, 47}));

    // target bass：m1 unknown/null → m2 bass/0 → m3 treble/-2；投影与 canonical effective 一致。
    CHECK(bass.staves[0].clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(bass.staves[0].key.has_value());
    REQUIRE(bass.staves[0].clef_changes.size() == 2);
    CHECK(bass.staves[0].clef_changes[0].measure == 2);
    CHECK(bass.staves[0].clef_changes[0].clef == skeleton::Clef::kBass);
    CHECK(bass.staves[0].clef_changes[1].measure == 3);
    CHECK(bass.staves[0].clef_changes[1].clef == skeleton::Clef::kTreble);
    REQUIRE(bass.staves[0].key_changes.size() == 2);
    CHECK(bass.staves[0].key_changes[0].measure == 2);
    CHECK(bass.staves[0].key_changes[0].fifths == 0);
    CHECK(bass.staves[0].key_changes[1].measure == 3);
    CHECK(bass.staves[0].key_changes[1].fifths == -2);
    CHECK(bass.measures[0].staves[0].clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(bass.measures[0].staves[0].key.has_value());
    CHECK(bass.measures[1].staves[0].key == (assemble::KeySignature{0, true}));
    CHECK(bass.measures[2].staves[0].clef == skeleton::Clef::kTreble);
    CHECK(bass.measures[2].staves[0].key == (assemble::KeySignature{-2, true}));
    // 旧目标投影：m1 unknown key 以 0 占位（canonical key 为空）；m3 key=-2。
    CHECK(document.measures[0].clef == skeleton::Clef::kUnknown);
    CHECK(document.measures[0].key_fifths == 0);
    CHECK(document.measures[2].key_fifths == -2);
    CHECK(bass.measures[0].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kE, 0, 2, 40}));
    CHECK(bass.measures[1].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kF, 1, 2, 42}));
    CHECK(bass.measures[2].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kG, -1, 2, 42}));

    const assemble::ScoreValidation target_validation = assemble::validate_score(document);
    CHECK(target_validation.errors.empty());
    const std::vector<common::TrackId> all{"vocal", "piano", "bass"};
    const assemble::ScoreValidation all_validation =
        assemble::validate_score(document, std::span<const common::TrackId>(all));
    CHECK(all_validation.errors.empty());
    const std::vector<common::TrackId> vocal_only{"vocal"};
    const assemble::ScoreValidation vocal_validation =
        assemble::validate_score(document, std::span<const common::TrackId>(vocal_only));
    CHECK(vocal_validation.errors.empty());
    CHECK(vocal_validation.lossy_reasons.empty());
    const std::vector<common::TrackId> piano_only{"piano"};
    const assemble::ScoreValidation piano_validation =
        assemble::validate_score(document, std::span<const common::TrackId>(piano_only));
    CHECK(piano_validation.errors.empty());
    CHECK(piano_validation.lossy_reasons.empty());
}

TEST_CASE("assemble CP5-A: 非目标 staff-only 临时号作用域；TAB target 音高仍由 string/fret",
          "[assemble][track][rows][accidental]") {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.target_track = "bass";
    skeleton.meta.target_staff = 0;
    skeleton.meta.clef = skeleton::Clef::kBass;
    skeleton.meta.key = skeleton::KeySignature{1, 0, true};
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    skeleton::SystemLayout system;
    system.index = 1;
    system.rows.push_back(staff_row({}, "vocal", 0, common::Instrument::kVocal, 0, false,
                                    skeleton::Clef::kBass, 0, true));
    system.rows.push_back(staff_row({}, "bass", 0, common::Instrument::kBass, -12, true,
                                    skeleton::Clef::kBass, 0, true));
    system.rows.push_back(tab_row("bass", 0, -12));
    skeleton.meta.systems.push_back(system);
    skeleton::MeasureCrop crop;
    crop.index = 1;
    crop.system = 1;
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    crop.multi_rest_count = 1;
    crop.box = common::Rect{0, 0, 400, 200};
    crop.deg = 17.0f;
    crop.staff_local_box = common::Rect{0, 0, 400, 80};
    crop.tab_local_box = common::Rect{0, 100, 400, 100};
    fill_crop_rows(crop, system);
    skeleton.measures.push_back(crop);
    measure::MeasureResult measures;
    {
        measure::MeasureCell entry;
        measure::MeasureData data;
        data.index = 1;
        data.time_beats = 4;
        data.time_beat_type = 4;
        for (int column = 0; column < 4; ++column) {
            measure::TabColumn tab_column;
            tab_column.x_ratio = 0.2f + static_cast<float>(column) * 0.2f;
            measure::TabNote note;
            note.string = 1;
            note.fret = 0; // 空弦发声音高 28；写谱 = 40 (E2)，与谱面 A4 无关。
            tab_column.notes.push_back(note);
            data.columns.push_back(std::move(tab_column));
        }
        entry.measure = std::move(data);
        measures.cells.push_back(std::move(entry));
    }
    const auto make_a4_heads = [](int index, const std::vector<float>& xs) {
        measure::StaffSymbols symbols = make_heads(index, {4, 4, 4, 4});
        for (std::size_t head = 0; head < xs.size(); ++head) {
            measure::NoteHead& notehead = symbols.noteheads[head];
            notehead.position = measure::NoteHeadPosition::kInSpace;
            notehead.line_index = -1;
            notehead.space_index = -4; // 低音谱表上方第 4 间 = A4
            notehead.cx = xs[head];
            notehead.cy = 86.0f;
        }
        return symbols;
    };
    const auto attach = [](measure::StaffSymbols& symbols, int head_index,
                           measure::AccidentalKind kind) {
        measure::Accidental accidental;
        accidental.kind = kind;
        accidental.notehead_index = head_index;
        symbols.accidentals.push_back(accidental);
    };

    // 目标 TAB 链：谱面符号带♯/♮（应与 TAB 不一致），但 target 音高仍只取 string/fret。
    measure::StaffSymbols target_symbols = make_a4_heads(1, {80.0f, 160.0f, 240.0f, 320.0f});
    attach(target_symbols, 0, measure::AccidentalKind::kSharp);
    attach(target_symbols, 2, measure::AccidentalKind::kNatural);
    const std::vector<measure::StaffSymbols> staff_symbols{target_symbols};

    std::vector<measure::StaffRowSymbols> rows;
    {
        auto vocal = row_base(1, 0, "vocal", 0, common::Instrument::kVocal, 0,
                              skeleton::Clef::kBass, 0, true, false);
        vocal.symbols = make_a4_heads(1, {40.0f, 100.0f, 160.0f, 220.0f});
        attach(vocal.symbols, 0, measure::AccidentalKind::kSharp);
        attach(vocal.symbols, 2, measure::AccidentalKind::kNatural);
        rows.push_back(std::move(vocal));
        rows.push_back(row_base(1, 1, "bass", 0, common::Instrument::kBass, -12,
                                skeleton::Clef::kBass, 0, true, true));
    }
    const auto layout =
        assemble::assemble_layout(skeleton, measures, metadata(), staff_symbols, rows);
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;
    REQUIRE(document.tracks.size() == 2);
    const assemble::Track& vocal = document.tracks[0];
    REQUIRE(vocal.measures[0].staves[0].beats.size() == 4);
    // 非目标 staff-only：A♯4 显式 → 后续同位置沿用 → 显式♮ → 后续沿用♮。
    const std::vector<int> expected_midi = {70, 70, 69, 69};
    for (std::size_t beat = 0; beat < expected_midi.size(); ++beat) {
        const assemble::Beat& content = vocal.measures[0].staves[0].beats[beat];
        REQUIRE(content.notes.size() == 1);
        const assemble::Note& note = content.notes[0];
        CHECK_FALSE(note.tab.has_value());
        CHECK(note.string == 0);
        CHECK(note.fret == 0);
        REQUIRE(note.written_pitch.has_value());
        CHECK(note.written_pitch->midi == expected_midi[beat]);
    }
    CHECK(vocal.measures[0].staves[0].beats[0].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kA, 1, 4, 70}));
    CHECK(vocal.measures[0].staves[0].beats[1].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kA, 1, 4, 70}));
    CHECK(vocal.measures[0].staves[0].beats[2].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kA, 0, 4, 69}));
    CHECK(vocal.measures[0].staves[0].beats[3].notes[0].written_pitch ==
          (common::Pitch{common::PitchStep::kA, 0, 4, 69}));

    // 目标 bass：4 拍全部来自 TAB 列（string 1/fret 0），canonical written=E2(40)。
    const assemble::Track& bass = document.tracks[1];
    REQUIRE(bass.measures[0].staves[0].beats.size() == 4);
    for (std::size_t beat = 0; beat < 4; ++beat) {
        const assemble::Beat& content = bass.measures[0].staves[0].beats[beat];
        REQUIRE(content.notes.size() == 1);
        const assemble::Note& note = content.notes[0];
        CHECK(note.tab == (common::TabPosition{1, 0}));
        CHECK(note.string == 1);
        CHECK(note.fret == 0);
        CHECK(note.written_pitch == (common::Pitch{common::PitchStep::kE, 0, 2, 40}));
        CHECK(note.written_pitch->midi == 40);
    }
    const std::vector<common::TrackId> all{"vocal", "bass"};
    const assemble::ScoreValidation all_validation =
        assemble::validate_score(document, std::span<const common::TrackId>(all));
    CHECK(all_validation.errors.empty());
    CHECK(assemble::validate_score(document).errors.empty());
    const std::vector<common::TrackId> vocal_only{"vocal"};
    const assemble::ScoreValidation vocal_validation =
        assemble::validate_score(document, std::span<const common::TrackId>(vocal_only));
    CHECK(vocal_validation.errors.empty());
    CHECK(vocal_validation.lossy_reasons.empty());
}
