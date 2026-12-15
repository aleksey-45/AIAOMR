// 装配/落拍阶段拆分的顺序回归：lossy 顺序、孤儿列与事件交错落拍、休止上数字丢弃。
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace writers = aiaomr::writers;

using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;

namespace {

std::vector<std::string> lossy_codes(const writers::LayoutResult& layout) {
    std::vector<std::string> codes;
    for (const writers::LossyReason& reason : layout.lossy_reasons) {
        codes.push_back(reason.code);
    }
    return codes;
}

writers::WriterMetadata metadata_with_tempo(std::string title) {
    writers::WriterMetadata metadata = make_metadata(std::move(title));
    metadata.tempo = 120;
    return metadata;
}

} // namespace

TEST_CASE("writers assemble: 各阶段 lossy 顺序与旧装配一致", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.meta.time_signatures.clear();
    skeleton.meta.barlines = {
        skeleton::BarlineMark{1, skeleton::BarlineKind::kRepeatEnd, skeleton::BarlineSide::kStart},
        skeleton::BarlineMark{1, skeleton::BarlineKind::kDouble, skeleton::BarlineSide::kStart},
        skeleton::BarlineMark{2, skeleton::BarlineKind::kFinal, skeleton::BarlineSide::kEnd},
        skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatEnd, skeleton::BarlineSide::kEnd},
        skeleton::BarlineMark{4, skeleton::BarlineKind::kRepeatStart,
                              skeleton::BarlineSide::kStart},
    };
    skeleton.meta.endings = {
        skeleton::EndingMark{2, 2, 9},
        skeleton::EndingMark{0, 1, 1},
        skeleton::EndingMark{2, 2, 2},
    };
    skeleton.meta.navigations.push_back(
        skeleton::NavigationMark{1, skeleton::NavigationKind::kSegno});
    skeleton.measures = {make_crop(1), make_crop(2), make_crop(3, 0)};
    REQUIRE(skeleton.measures[2].multi_rest_count == 0);

    measure::MeasureResult measures;
    const auto append_cell = [&](int index, bool with_column) {
        measure::MeasureCell cell;
        measure::MeasureData data;
        data.index = index;
        if (with_column) {
            measure::TabColumn column;
            column.x_ratio = 0.1f;
            measure::TabNote note;
            note.string = 1;
            note.fret = 3;
            column.notes.push_back(note);
            data.columns.push_back(std::move(column));
        }
        cell.measure = std::move(data);
        measures.cells.push_back(std::move(cell));
    };
    append_cell(1, true);
    append_cell(2, false);
    append_cell(2, false);  // 重复 index：测量层只取第一份
    append_cell(99, false); // 没有对应显示格

    const auto layout = writers::assemble_layout(skeleton, measures, metadata_with_tempo("Order"));
    REQUIRE(layout.ok());
    const std::vector<std::string> expected = {
        "measure_data_duplicate", "column_no_head",           "repeat_close_unmatched",
        "barline_unmatched",      "ending_pass_invalid",      "ending_range_invalid",
        "navigation_dropped",     "multi_rest_count_invalid", "repeat_count_defaulted",
        "repeat_open_lost",       "measure_data_unmatched",   "time_signature_defaulted",
    };
    CHECK(lossy_codes(layout.value()) == expected);

    const writers::ScoreDocument& document = layout.value().document;
    REQUIRE(document.measures.size() == 3);
    CHECK(document.measures[0].source_index == 1);
    CHECK(document.measures[1].source_index == 2);
    CHECK(document.measures[2].source_index == 3);
    CHECK(document.measures[0].repeat_close == -1);
    CHECK(document.measures[1].repeat_close == 2);
    CHECK(document.measures[1].repeat_alternative == 2);
    CHECK(document.measures[1].barline == writers::BarlineStyle::kFinal);
    REQUIRE(document.measures[0].beats.size() == 1);
    CHECK(document.measures[0].beats[0].duration == writers::DurationValue::kQuarter);
    CHECK(document.measures[0].beats[0].notes.front().fret == 3);
    CHECK(document.measures[2].beats.empty());
}

TEST_CASE("writers rhythm: 孤儿列按 x 交错落拍，休止上数字丢弃并保留诊断", "[writers][rhythm]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton::MeasureCrop crop = make_crop(1);
    crop.box = common::Rect{0, 0, 400, 200};
    crop.image.width = 400;
    crop.image.height = 200;
    crop.image.channels = 1;
    crop.deg = 17.0f;
    skeleton.measures = {crop};

    measure::StaffSymbols symbols;
    symbols.index = 1;
    const auto add_head = [&](float cx) {
        measure::NoteHead head;
        head.cx = cx;
        head.cy = 86.0f;
        head.box = common::Rect{static_cast<int>(cx) - 10, 80, 20, 12};
        head.fill = measure::NoteHeadFill::kFilled;
        symbols.noteheads.push_back(head);
        measure::Stem stem;
        stem.x = cx + 10.0f;
        stem.beam_layers = 1; // 八分
        stem.notehead_indices = {static_cast<int>(symbols.noteheads.size()) - 1};
        symbols.stems.push_back(std::move(stem));
    };
    add_head(40.0f);
    add_head(200.0f);

    measure::RestData rests;
    rests.index = 1;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kQuarter;
    rest.box = common::Rect{115, 90, 10, 10}; // 页面 x = 0 + 115 + 10/2
    rests.rests.push_back(rest);

    measure::MeasureResult measures;
    measure::MeasureCell cell;
    measure::MeasureData data;
    data.index = 1;
    data.time_beats = 4;
    data.time_beat_type = 4;
    const auto add_column = [&](float ratio, int fret) {
        measure::TabColumn column;
        column.x_ratio = ratio;
        measure::TabNote note;
        note.string = 1;
        note.fret = fret;
        column.notes.push_back(note);
        data.columns.push_back(std::move(column));
    };
    add_column(0.10f, 3); // x=40 命中事件 0
    add_column(0.20f, 4); // x=80 事件 0 与休止之间的孤儿列
    add_column(0.30f, 5); // x=120 落在休止上，丢弃
    add_column(0.50f, 6); // x=200 命中事件 2
    add_column(0.75f, 7); // x=300 尾部孤儿列
    cell.measure = std::move(data);
    cell.rests = std::move(rests);
    measures.cells.push_back(std::move(cell));

    const auto layout =
        writers::assemble_layout(skeleton, measures, metadata_with_tempo("Order"), {symbols});
    REQUIRE(layout.ok());
    const writers::LayoutResult& value = layout.value();
    const writers::Measure& measure = value.document.measures.front();
    REQUIRE(measure.beats.size() == 5);
    CHECK(measure.beats[0].duration == writers::DurationValue::kEighth);
    REQUIRE(measure.beats[0].notes.size() == 1);
    CHECK(measure.beats[0].notes.front().fret == 3);
    CHECK(measure.beats[1].duration == writers::DurationValue::kQuarter);
    REQUIRE(measure.beats[1].notes.size() == 1);
    CHECK(measure.beats[1].notes.front().fret == 4);
    CHECK(measure.beats[2].kind == writers::BeatKind::kRest);
    CHECK(measure.beats[3].duration == writers::DurationValue::kEighth);
    REQUIRE(measure.beats[3].notes.size() == 1);
    CHECK(measure.beats[3].notes.front().fret == 6);
    CHECK(measure.beats[4].duration == writers::DurationValue::kQuarter);
    REQUIRE(measure.beats[4].notes.size() == 1);
    CHECK(measure.beats[4].notes.front().fret == 7);
    CHECK(lossy_codes(value) == std::vector<std::string>{"column_over_rest", "column_no_head"});

    REQUIRE(value.alignment.size() == 1);
    const writers::MeasureAlignment& alignment = value.alignment.front();
    CHECK(alignment.measure_index == 1);
    CHECK(alignment.bar_ticks == 3840);
    CHECK(alignment.beats_ticks == 3840);
    CHECK(alignment.events_without_columns == 0);
    CHECK(alignment.columns_dropped == 1);
    REQUIRE(alignment.columns.size() == 5);
    const std::vector<std::string> statuses{"matched", "defaulted", "matched", "defaulted",
                                            "dropped"};
    for (std::size_t index = 0; index < statuses.size(); ++index) {
        CHECK(alignment.columns[index].status == statuses[index]);
    }
    CHECK(alignment.columns[0].x == Catch::Approx(40.0));
    CHECK(alignment.columns[1].x == Catch::Approx(80.0));
    CHECK(alignment.columns[2].x == Catch::Approx(200.0));
    CHECK(alignment.columns[3].x == Catch::Approx(300.0));
    CHECK(alignment.columns[4].x == Catch::Approx(120.0));
    CHECK(alignment.columns[0].tick == 0);
    CHECK(alignment.columns[1].tick == 480);
    CHECK(alignment.columns[2].tick == 2400);
    CHECK(alignment.columns[3].tick == 2880);
}
