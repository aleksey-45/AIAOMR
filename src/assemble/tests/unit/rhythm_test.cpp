#include "catch_amalgamated.hpp"

#include <string>
#include <utility>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/assemble/api.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;

using aiaomr::test_support::has_lossy_code;

namespace {

skeleton::MeasureCrop make_crop(int index, int multi_rest_count = 1) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.box = common::Rect{0, 0, 400, 200};
    crop.image.width = 400;
    crop.image.height = 200;
    crop.image.channels = 1;
    crop.image.pixels.assign(400 * 200, 255);
    crop.deg = 17.0f;
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    crop.multi_rest_count = multi_rest_count;
    return crop;
}

skeleton::SkeletonResult make_skeleton(std::vector<skeleton::MeasureCrop> crops, int beats = 4,
                                       int beat_type = 4) {
    skeleton::SkeletonResult skeleton;
    skeleton.measures = std::move(crops);
    skeleton.meta.string_count = 4;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, beats, beat_type});
    return skeleton;
}

measure::RestData make_rests(measure::RestKind kind, bool full_bar = true) {
    measure::RestData rests;
    rests.index = 1;
    measure::StaffRest rest;
    rest.kind = kind;
    rest.full_bar = full_bar;
    rests.rests.push_back(rest);
    return rests;
}

measure::MeasureResult make_measures(int index, std::vector<float> column_ratios) {
    measure::MeasureResult result;
    measure::MeasureCell cell;
    measure::MeasureData data;
    data.index = index;
    data.time_beats = 4;
    data.time_beat_type = 4;
    for (std::size_t column_index = 0; column_index < column_ratios.size(); ++column_index) {
        measure::TabColumn column;
        column.x_ratio = column_ratios[column_index];
        measure::TabNote note;
        note.string = 1;
        note.fret = static_cast<int>(column_index) + 3;
        column.notes.push_back(note);
        data.columns.push_back(std::move(column));
    }
    cell.measure = std::move(data);
    result.cells.push_back(std::move(cell));
    return result;
}

measure::StaffSymbols make_symbols(int index, int head_count) {
    measure::StaffSymbols symbols;
    symbols.index = index;
    for (int head = 0; head < head_count; ++head) {
        measure::NoteHead notehead;
        notehead.cx = 40.0f + static_cast<float>(head) * 45.0f;
        notehead.cy = 86.0f;
        notehead.box = common::Rect{static_cast<int>(notehead.cx) - 10, 80, 20, 12};
        notehead.fill = measure::NoteHeadFill::kFilled;
        symbols.noteheads.push_back(notehead);
        measure::Stem stem;
        stem.x = notehead.cx + 10.0f;
        stem.beam_layers = 1; // 八分
        stem.flag_hooks = 0;
        stem.notehead_indices = {head};
        symbols.stems.push_back(std::move(stem));
    }
    return symbols;
}

// 按五线 line_index（0 最上、4 最下）摆符头：用于 slur 端点音高方向（hammer-on/pull-off）。
measure::StaffSymbols make_line_symbols(int index, std::vector<int> lines) {
    measure::StaffSymbols symbols;
    symbols.index = index;
    for (std::size_t head = 0; head < lines.size(); ++head) {
        measure::NoteHead notehead;
        notehead.cx = 40.0f + static_cast<float>(head) * 200.0f;
        notehead.cy = 86.0f;
        notehead.box = common::Rect{static_cast<int>(notehead.cx) - 10, 80, 20, 12};
        notehead.fill = measure::NoteHeadFill::kFilled;
        notehead.line_index = lines[head];
        notehead.space_index = -1;
        notehead.position = measure::NoteHeadPosition::kOnLine;
        symbols.noteheads.push_back(notehead);
        measure::Stem stem;
        stem.x = notehead.cx + 10.0f;
        stem.beam_layers = 1; // 八分
        stem.flag_hooks = 0;
        stem.notehead_indices = {static_cast<int>(head)};
        symbols.stems.push_back(std::move(stem));
    }
    return symbols;
}

assemble::WriterMetadata make_metadata() {
    assemble::WriterMetadata metadata;
    metadata.title = "Rhythm";
    metadata.tempo = 120;
    return metadata;
}

} // namespace

TEST_CASE("writers rhythm: staff 八分音符 + TAB 列装配 beats", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    const measure::MeasureResult measures =
        make_measures(1, {0.10f, 0.2125f, 0.325f, 0.4375f, 0.55f, 0.6625f, 0.775f, 0.8875f});
    const std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 8)};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 8);
    for (const assemble::Beat& beat : measure.beats) {
        CHECK(beat.kind == assemble::BeatKind::kNormal);
        CHECK(beat.duration == assemble::DurationValue::kEighth);
        CHECK(beat.dotted == false);
        REQUIRE(beat.notes.size() == 1);
    }
    CHECK(measure.beats.front().notes.front().fret == 3);
}

TEST_CASE("writers rhythm: slur connector 产出起止 span（含中间拍、终点不标位）",
          "[writers][rhythm][slur]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    const measure::MeasureResult measures =
        make_measures(1, {0.10f, 0.2125f, 0.325f, 0.4375f, 0.55f, 0.6625f, 0.775f, 0.8875f});
    std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 8)};
    measure::ConnectorMark slur;
    slur.kind = "slur";
    slur.from_head = 1;
    slur.to_head = 4;
    symbols[0].connectors.push_back(slur);

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 8);
    for (const assemble::Beat& beat : measure.beats) {
        REQUIRE(beat.notes.size() == 1);
    }
    // 事件 1..4 → beat 1..4 为闭区间端点（两端都含；writer 写 Legato 链覆盖 1..4）。
    REQUIRE(measure.slurs.size() == 1);
    CHECK(measure.slurs[0].from_beat == 1);
    CHECK(measure.slurs[0].to_beat == 4);
    // 本用例谱号未知 → 端点音高判不出 → 不猜方向，保留 generic slur。
    CHECK(measure.slurs[0].kind == assemble::SlurKind::kSlur);
}

TEST_CASE("writers rhythm: slur kind 由端点发声音高决定（hammer-on/pull-off/相等不猜）",
          "[writers][rhythm][slur]") {
    const auto slurs_for = [](int from_line, int to_line) {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        skeleton.meta.clef = skeleton::Clef::kBass;
        measure::StaffSymbols symbols = make_line_symbols(1, {from_line, to_line});
        measure::ConnectorMark slur;
        slur.kind = "slur";
        slur.from_head = 0;
        slur.to_head = 1;
        symbols.connectors.push_back(slur);
        const measure::MeasureResult measures = make_measures(1, {});
        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        return layout.value().document.measures.front().slurs;
    };
    // 低音谱号线 4=G2(31)、线 3=B2(35)：后音更高 → hammer-on，更低 → pull-off。
    SECTION("后音更高 → kHammerOn") {
        const std::vector<assemble::SlurSpan> slurs = slurs_for(4, 3);
        REQUIRE(slurs.size() == 1);
        CHECK(slurs[0].from_beat == 0);
        CHECK(slurs[0].to_beat == 1);
        CHECK(slurs[0].kind == assemble::SlurKind::kHammerOn);
    }
    SECTION("后音更低 → kPullOff") {
        const std::vector<assemble::SlurSpan> slurs = slurs_for(3, 4);
        REQUIRE(slurs.size() == 1);
        CHECK(slurs[0].kind == assemble::SlurKind::kPullOff);
    }
    SECTION("两端同音高 → generic kSlur") {
        const std::vector<assemble::SlurSpan> slurs = slurs_for(4, 4);
        REQUIRE(slurs.size() == 1);
        CHECK(slurs[0].kind == assemble::SlurKind::kSlur);
    }
}

TEST_CASE("writers rhythm: tie 延续没有 TAB 列时沿用前一音高", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 8)};
    measure::ConnectorMark tie;
    tie.kind = "tie";
    tie.from_head = 3;
    tie.to_head = 4;
    symbols[0].connectors.push_back(tie);
    // 第 5 个符头（index=4）是 tie 延续，TAB 不重复写数字。
    const measure::MeasureResult measures =
        make_measures(1, {0.10f, 0.2125f, 0.325f, 0.4375f, 0.6625f, 0.775f, 0.8875f});

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 8);
    REQUIRE(measure.beats[4].notes.size() == 1);
    CHECK(measure.beats[4].notes.front().kind == assemble::NoteKind::kTie);
    CHECK(measure.beats[4].notes.front().fret == measure.beats[3].notes.front().fret);
}

TEST_CASE("writers rhythm: 休止来自 RestData，不补猜", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    measure::MeasureResult measures = make_measures(1, {});
    measures.cells[0].rests = make_rests(measure::RestKind::kWhole);
    const std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 0)};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 1);
    CHECK(measure.beats[0].kind == assemble::BeatKind::kRest);
    CHECK(measure.beats[0].duration == assemble::DurationValue::kWhole);
}

TEST_CASE("writers rhythm: 3/4 整小节休止时值精确等于小节", "[writers][rhythm]") {
    skeleton::MeasureCrop crop = make_crop(1);
    crop.time_beats = 3;
    crop.time_beat_type = 4;
    skeleton::SkeletonResult skeleton = make_skeleton({crop}, 3, 4);
    measure::MeasureResult measures = make_measures(1, {});
    measures.cells[0].measure->time_beats = 3;
    measures.cells[0].measure->time_beat_type = 4;
    measures.cells[0].rests = make_rests(measure::RestKind::kWhole);
    const std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 0)};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 1);
    CHECK(measure.beats[0].kind == assemble::BeatKind::kRest);
    // 3/4 = 2880 tick：附点二分休止，而不是 3840 的全休止。
    CHECK(measure.beats[0].duration == assemble::DurationValue::kHalf);
    CHECK(measure.beats[0].dotted);
}

TEST_CASE("writers rhythm: 附点以 measure dot_count 为准（无/过期 DotMark）", "[writers][rhythm]") {
    SECTION("measure 确认 dot_count=1 但 DotMark 留空") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 1)};
        // measure 已确认一个附点但 DotMark 留空：writers 不得再按几何补判或否决。
        symbols[0].noteheads[0].dot_count = 1;
        symbols[0].noteheads[0].dotted = true;
        const measure::MeasureResult measures = make_measures(1, {0.10f});

        const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
        REQUIRE(layout.ok());
        const assemble::Measure& measure = layout.value().document.measures.front();
        REQUIRE(measure.beats.size() == 1);
        CHECK(measure.beats[0].duration == assemble::DurationValue::kEighth);
        CHECK(measure.beats[0].dotted);
    }
    SECTION("过期 DotMark 几何不得覆盖 measure dot_count=0") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 1)};
        // 旧 writers 几何会接受这个紧贴符头右侧的 8x8 点；measure 已判 dot_count=0，必须以它为准。
        symbols[0].noteheads[0].dot_count = 0;
        symbols[0].noteheads[0].dotted = false;
        measure::DotMark stale;
        stale.box = common::Rect{54, 82, 8, 8};
        stale.notehead_index = 0;
        stale.center_x = 58.0f;
        stale.center_y = 86.0f;
        symbols[0].dots.push_back(stale);
        const measure::MeasureResult measures = make_measures(1, {0.10f});

        const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
        REQUIRE(layout.ok());
        const assemble::Measure& measure = layout.value().document.measures.front();
        REQUIRE(measure.beats.size() == 1);
        CHECK(measure.beats[0].duration == assemble::DurationValue::kEighth);
        CHECK_FALSE(measure.beats[0].dotted);
    }
}

TEST_CASE("writers rhythm: 双附点显式 lossy 回落四分，不静默写成单附点", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 1)};
    symbols[0].noteheads[0].dot_count = 2;
    symbols[0].noteheads[0].dotted = true;
    for (int index = 0; index < 2; ++index) {
        measure::DotMark mark;
        mark.box = common::Rect{50 + index * 8, 82, 7, 8};
        mark.notehead_index = 0;
        mark.center_x = static_cast<float>(54 + index * 8);
        mark.center_y = 86.0f;
        symbols[0].dots.push_back(mark);
    }

    const measure::MeasureResult measures = make_measures(1, {0.10f});
    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 1);
    // 双附点无法表达：按默认四分写出，dotted 关掉，并记 duration_defaulted lossy。
    CHECK(measure.beats[0].duration == assemble::DurationValue::kQuarter);
    CHECK_FALSE(measure.beats[0].dotted);
    CHECK(has_lossy_code(layout.value(), "duration_defaulted"));
}

TEST_CASE("writers rhythm: 无符头的 TAB 列按默认四分补写（不再整列丢弃）", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    // 只有 1 个符头（x=40）但 2 个数字列（x=40、x=240）：第二列没有 staff 时值证据，
    // 仍按默认四分写出并记 lossy，不再 dropped。
    const measure::MeasureResult measures = make_measures(1, {0.10f, 0.60f});
    const std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 1)};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 2);
    CHECK(measure.beats[0].duration == assemble::DurationValue::kEighth);
    CHECK(measure.beats[1].duration == assemble::DurationValue::kQuarter);
    REQUIRE(measure.beats[1].notes.size() == 1);
    CHECK(has_lossy_code(layout.value(), "column_no_head"));
    REQUIRE(layout.value().alignment.size() == 1);
    int defaulted_columns = 0;
    int matched_columns = 0;
    for (const assemble::AlignedColumn& column : layout.value().alignment.front().columns) {
        if (column.status == "defaulted") {
            ++defaulted_columns;
        }
        if (column.status == "matched") {
            ++matched_columns;
        }
    }
    CHECK(defaulted_columns == 1);
    CHECK(matched_columns == 1);
    CHECK(layout.value().alignment.front().columns_dropped == 0);
}

TEST_CASE("writers rhythm: 只有 staff 时用谱面音高换算弦品", "[writers][rhythm]") {
    skeleton::MeasureCrop crop = make_crop(1);
    crop.staff_lines = {60.0f, 77.0f, 94.0f, 111.0f, 128.0f};
    skeleton::SkeletonResult skeleton = make_skeleton({crop});
    skeleton.meta.clef = skeleton::Clef::kBass;
    // 最下线（line_index=4）= G2；标准贝斯调弦 E1/A1/D2/G2。
    measure::StaffSymbols symbols;
    symbols.index = 1;
    measure::NoteHead head;
    head.cx = 100.0f;
    head.cy = 128.0f;
    head.box = common::Rect{90, 120, 20, 12};
    head.line_index = 4;
    head.space_index = -1;
    head.position = measure::NoteHeadPosition::kOnLine;
    head.fill = measure::NoteHeadFill::kFilled;
    symbols.noteheads.push_back(head);
    measure::Stem stem;
    stem.x = 110.0f;
    stem.beam_layers = 0;
    stem.notehead_indices = {0};
    symbols.stems.push_back(stem);

    assemble::WriterMetadata metadata = make_metadata();
    metadata.tuning = {28, 33, 38, 43};
    metadata.fret_count = 24;
    const measure::MeasureResult measures = make_measures(1, {});

    const auto layout = assemble::assemble_layout(skeleton, measures, metadata, {symbols});
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 1);
    REQUIRE(measure.beats[0].notes.size() == 1);
    CHECK(measure.beats[0].kind == assemble::BeatKind::kNormal);
    // G2 发声音高 31 = 4 弦空弦（调弦 43 是 G2？不：43 是 G2 写谱，发声音高 31）。
    const assemble::Note& note = measure.beats[0].notes.front();
    CHECK(note.string == 1);
    CHECK(note.fret == 3);
}

TEST_CASE("writers rhythm: 时值合计不足时不追加休止拍", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    // 4/4 只有 1 个四分音符（960 tick）：缺的 2880 不合成 rest beat，
    // 只由写层记 duration_gap lossy（Guitar Pro 会自行按拍号显示补齐）。
    std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 1)};
    symbols[0].stems[0].beam_layers = 0;
    const measure::MeasureResult measures = make_measures(1, {0.10f});

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 1);
    CHECK(measure.beats[0].kind == assemble::BeatKind::kNormal);
    int rest_beats = 0;
    for (const assemble::Beat& beat : measure.beats) {
        if (beat.kind == assemble::BeatKind::kRest) {
            ++rest_beats;
        }
    }
    CHECK(rest_beats == 0);
}

TEST_CASE("writers rhythm: 有效调号单源（忽略 measure<=0 的 key_change）", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    skeleton.meta.clef = skeleton::Clef::kBass;
    skeleton.meta.key_changes.push_back(skeleton::KeySignature{0, 1, true});
    std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 1)};
    // 第三线 F3（发声音高 F2=41 → 3 弦 3 品）；若 measure<=0 的升号被应用会变成 F#2 → 4 品。
    symbols[0].noteheads[0].line_index = 1;
    symbols[0].noteheads[0].space_index = -1;
    symbols[0].noteheads[0].position = measure::NoteHeadPosition::kOnLine;
    assemble::WriterMetadata metadata = make_metadata();
    metadata.tuning = {28, 33, 38, 43};
    metadata.fret_count = 24;
    const measure::MeasureResult measures = make_measures(1, {});

    const auto layout = assemble::assemble_layout(skeleton, measures, metadata, symbols);
    REQUIRE(layout.ok());
    const assemble::Measure& measure = layout.value().document.measures.front();
    CHECK(measure.key_fifths == 0);
    REQUIRE(measure.beats.size() == 1);
    REQUIRE(measure.beats[0].notes.size() == 1);
    CHECK(measure.beats[0].notes[0].string == 3);
    CHECK(measure.beats[0].notes[0].fret == 3);
}
