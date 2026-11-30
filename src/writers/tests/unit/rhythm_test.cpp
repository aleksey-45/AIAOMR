#include "catch_amalgamated.hpp"

#include <string>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace writers = aiaomr::writers;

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

writers::WriterMetadata make_metadata() {
    writers::WriterMetadata metadata;
    metadata.title = "Rhythm";
    metadata.tempo = 120;
    return metadata;
}

} // namespace

TEST_CASE("writers rhythm: staff 八分音符 + TAB 列装配 beats", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton;
    skeleton.measures = {make_crop(1)};
    skeleton.meta.string_count = 4;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    const measure::MeasureResult measures =
        make_measures(1, {0.10f, 0.2125f, 0.325f, 0.4375f, 0.55f, 0.6625f, 0.775f, 0.8875f});
    const std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 8)};

    const auto layout = writers::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const writers::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 8);
    for (const writers::Beat& beat : measure.beats) {
        CHECK(beat.kind == writers::BeatKind::kNormal);
        CHECK(beat.duration == writers::DurationValue::kEighth);
        CHECK(beat.dotted == false);
        REQUIRE(beat.notes.size() == 1);
    }
    CHECK(measure.beats.front().notes.front().fret == 3);
}

TEST_CASE("writers rhythm: tie 延续没有 TAB 列时沿用前一音高", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton;
    skeleton.measures = {make_crop(1)};
    skeleton.meta.string_count = 4;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 8)};
    measure::ConnectorMark tie;
    tie.kind = "tie";
    tie.from_head = 3;
    tie.to_head = 4;
    symbols[0].connectors.push_back(tie);
    // 第 5 个符头（index=4）是 tie 延续，TAB 不重复写数字。
    const measure::MeasureResult measures =
        make_measures(1, {0.10f, 0.2125f, 0.325f, 0.4375f, 0.6625f, 0.775f, 0.8875f});

    const auto layout = writers::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const writers::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 8);
    REQUIRE(measure.beats[4].notes.size() == 1);
    CHECK(measure.beats[4].notes.front().kind == writers::NoteKind::kTie);
    CHECK(measure.beats[4].notes.front().fret == measure.beats[3].notes.front().fret);
}

TEST_CASE("writers rhythm: 休止来自 RestData，不补猜", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton;
    skeleton.measures = {make_crop(1)};
    skeleton.meta.string_count = 4;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    measure::MeasureResult measures = make_measures(1, {});
    measure::RestData rests;
    rests.index = 1;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kWhole;
    rest.full_bar = true;
    rests.rests.push_back(rest);
    measures.cells[0].rests = std::move(rests);
    const std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 0)};

    const auto layout = writers::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const writers::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 1);
    CHECK(measure.beats[0].kind == writers::BeatKind::kRest);
    CHECK(measure.beats[0].duration == writers::DurationValue::kWhole);
}

TEST_CASE("writers rhythm: 多小节休止展开为整小节休止", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton;
    skeleton.measures = {make_crop(1, 3)};
    skeleton.meta.string_count = 4;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    const auto layout = writers::assemble_layout(skeleton, make_measures(1, {}), make_metadata(),
                                                 std::vector<measure::StaffSymbols>{});
    REQUIRE(layout.ok());
    REQUIRE(layout.value().document.measures.size() == 3);
    for (const writers::Measure& measure : layout.value().document.measures) {
        REQUIRE(measure.beats.size() == 1);
        CHECK(measure.beats[0].kind == writers::BeatKind::kRest);
        CHECK(measure.beats[0].duration == writers::DurationValue::kWhole);
    }
}

TEST_CASE("writers rhythm: 无符头的 TAB 列按拍号网格补拍", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton;
    skeleton.measures = {make_crop(1)};
    skeleton.meta.string_count = 4;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    // 只有 1 个符头（x=40）但 2 个数字列（x=40、x=240）：第二列必须按 4/4 网格补一拍，
    // 且不能补出小节外的时值（未补的部分记 duration_gap，不猜）。
    const measure::MeasureResult measures = make_measures(1, {0.10f, 0.60f});
    const std::vector<measure::StaffSymbols> symbols = {make_symbols(1, 1)};

    const auto layout = writers::assemble_layout(skeleton, measures, make_metadata(), symbols);
    REQUIRE(layout.ok());
    const writers::Measure& measure = layout.value().document.measures.front();
    REQUIRE(measure.beats.size() == 2);
    CHECK(measure.beats[0].duration == writers::DurationValue::kEighth);
    CHECK(measure.beats[1].duration == writers::DurationValue::kQuarter);
    REQUIRE(measure.beats[1].notes.size() == 1);

    bool filled = false;
    for (const writers::LossyReason& reason : layout.value().lossy_reasons) {
        if (reason.code == "beat_filled_for_orphan_column") {
            filled = true;
        }
    }
    CHECK(filled);
    // 合计缺口由写层 validate 标 duration_gap（不在 assemble 结果里），这里只核对 beat 合计。
    int ticks = 0;
    for (const writers::Beat& beat : measure.beats) {
        const int base = 960 * 4 / static_cast<int>(beat.duration);
        ticks += beat.dotted ? base * 3 / 2 : base;
    }
    CHECK(ticks == 1440);
    REQUIRE(layout.value().alignment.size() == 1);
    int filled_columns = 0;
    int matched_columns = 0;
    for (const writers::AlignedColumn& column : layout.value().alignment.front().columns) {
        if (column.status == "filled") {
            ++filled_columns;
        }
        if (column.status == "matched") {
            ++matched_columns;
        }
    }
    CHECK(filled_columns == 1);
    CHECK(matched_columns == 1);
}
