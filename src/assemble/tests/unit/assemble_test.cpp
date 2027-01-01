// writers 装配（非 beat 半部）：多小节展开、拍号/调号、反复/结尾、默认调弦与 warning。
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/assemble/api.hpp"
#include "catch_amalgamated.hpp"
#include "writers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace assemble = aiaomr::assemble;

using aiaomr::test_support::has_lossy_code;
using aiaomr::test_support::has_warning;
using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_measures;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;

namespace {

// 整小节休止（time=0 → meta 拍号）与对应 staff symbols；两个 time-signature 用例共用。
measure::MeasureResult full_bar_rest_measures() {
    measure::MeasureResult measures = make_measures({1});
    measures.cells[0].measure->time_beats = 0;
    measures.cells[0].measure->time_beat_type = 0;
    measure::RestData rests;
    rests.index = 1;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kWhole;
    rest.full_bar = true;
    rests.rests.push_back(rest);
    measures.cells[0].rests = std::move(rests);
    return measures;
}

std::vector<measure::StaffSymbols> rest_symbols() {
    std::vector<measure::StaffSymbols> symbols(1);
    symbols[0].index = 1;
    return symbols;
}

skeleton::SkeletonResult skeleton_with(std::vector<skeleton::MeasureCrop> crops, int strings = 4) {
    skeleton::SkeletonResult skeleton = make_skeleton(strings);
    skeleton.measures = std::move(crops);
    return skeleton;
}

// 常见路径：默认 T/A 元数据 + 由 indices 生成 MeasureResult。
common::Result<assemble::LayoutResult> assemble_for(const skeleton::SkeletonResult& skeleton,
                                                    std::vector<int> indices, int strings = 4) {
    return assemble::assemble_layout(skeleton, make_measures(indices),
                                     make_metadata("T", "A", strings));
}

} // namespace

TEST_CASE("writers assemble: 多小节休止展开 + 默认调弦 + 谱号按显示格传播", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1), make_crop(2, 3)});
    // measure<=0 的 clef_change 忽略；显示格 2 起为 unknown，展开出的 3 个物理小节同源。
    skeleton.meta.clef_changes = {skeleton::ClefChange{0, skeleton::Clef::kUnknown},
                                  skeleton::ClefChange{2, skeleton::Clef::kUnknown}};
    const auto layout = assemble_for(skeleton, {1, 2});
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;
    CHECK(document.header.string_count == 4);
    const std::vector<int> expected_tuning{28, 33, 38, 43};
    CHECK(document.header.tuning == expected_tuning);
    REQUIRE(document.measures.size() == 4);
    CHECK(document.measures[0].source_index == 1);
    CHECK(document.measures[0].clef == skeleton::Clef::kBass);
    CHECK(document.measures[1].source_index == 2);
    CHECK(document.measures[1].clef == skeleton::Clef::kUnknown);
    CHECK(document.measures[2].source_index == 2);
    CHECK(document.measures[2].clef == skeleton::Clef::kUnknown);
    CHECK(document.measures[3].source_index == 2);
    CHECK(document.measures[3].clef == skeleton::Clef::kUnknown);
    CHECK(document.measures[3].index == 4);
    CHECK(has_warning(layout.value(), "标准贝斯调弦"));
}

TEST_CASE("writers assemble: 拍号/调号/谱号变化 + 反复/结尾/导航保留", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1), make_crop(2)}, 5);
    skeleton.meta.time_signatures = {skeleton::TimeSignature{1, 4, 4},
                                     skeleton::TimeSignature{2, 3, 4}};
    skeleton.meta.key = skeleton::KeySignature{1, -2, true};
    skeleton.meta.key_changes.push_back(skeleton::KeySignature{2, 3, false});
    skeleton.meta.clef_changes.push_back(skeleton::ClefChange{2, skeleton::Clef::kUnknown});
    skeleton.meta.barlines.push_back(skeleton::BarlineMark{1, skeleton::BarlineKind::kRepeatStart,
                                                           skeleton::BarlineSide::kStart});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatEnd, skeleton::BarlineSide::kEnd});
    skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{2, 3});
    skeleton.meta.endings.push_back(skeleton::EndingMark{2, 2, 2});
    skeleton.meta.navigations.push_back(
        skeleton::NavigationMark{2, skeleton::NavigationKind::kSegno});

    measure::MeasureResult measures = make_measures({1, 2});
    measures.cells[1].measure->time_beats = 3;

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata("T", "A", 5));
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;
    REQUIRE(document.measures.size() == 2);
    CHECK(document.measures[0].time_beats == 4);
    CHECK(document.measures[0].time_beat_type == 4);
    CHECK(document.measures[0].key_fifths == -2);
    CHECK(document.measures[0].key_major);
    CHECK(document.measures[0].clef == skeleton::Clef::kBass);
    CHECK(document.measures[0].repeat_open);
    CHECK(document.measures[1].time_beats == 3);
    CHECK(document.measures[1].key_fifths == 3);
    CHECK_FALSE(document.measures[1].key_major);
    CHECK(document.measures[1].clef == skeleton::Clef::kUnknown);
    CHECK(document.measures[1].repeat_close == 3);
    CHECK(document.measures[1].repeat_alternative == 2);
    // 导航保留在模型中（显示格 index 语义）；GP7 写层记 lossy，装配层不记。
    REQUIRE(document.navigations.size() == 1);
    CHECK(document.navigations[0].measure == 2);
    CHECK(document.navigations[0].kind == skeleton::NavigationKind::kSegno);
    CHECK_FALSE(has_lossy_code(layout.value(), "navigation_dropped"));
    CHECK_FALSE(has_warning(layout.value(), "导航记号未写出"));
    CHECK_FALSE(has_lossy_code(layout.value(), "time_signature_defaulted"));
}

TEST_CASE("writers assemble: 反复结束次数不可读按 x2 写出并标 lossy", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatEnd, skeleton::BarlineSide::kEnd});
    // 故意不填 repeat_counts：RepeatMark.times=0 表示“检出反复结束但次数不可读”。
    skeleton.measures = {make_crop(1), make_crop(2)};

    const auto layout =
        assemble::assemble_layout(skeleton, make_measures({1, 2}), make_metadata("T", "A", 4));
    REQUIRE(layout.ok());
    REQUIRE(layout.value().document.measures.size() == 2);
    // 结构仍按 x2 写出，但不能静默：warning + 结构化 lossy，strict 会拒绝。
    CHECK(layout.value().document.measures[1].repeat_close == 2);
    CHECK(has_warning(layout.value(), "反复结束次数不可读"));
    CHECK(has_lossy_code(layout.value(), "repeat_count_defaulted"));
}

TEST_CASE("writers assemble: kRepeatBoth 同时关/开", "[writers][assemble]") {
    SECTION("右缘：关本格、开下一格") {
        skeleton::SkeletonResult skeleton =
            skeleton_with({make_crop(1), make_crop(2), make_crop(3)});
        skeleton.meta.barlines.push_back(skeleton::BarlineMark{
            2, skeleton::BarlineKind::kRepeatBoth, skeleton::BarlineSide::kEnd});
        skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{2, 2});
        const auto layout = assemble_for(skeleton, {1, 2, 3});
        REQUIRE(layout.ok());
        const auto& measures = layout.value().document.measures;
        REQUIRE(measures.size() == 3);
        CHECK(measures[1].repeat_close == 2);
        CHECK(measures[2].repeat_open);
    }
    SECTION("左缘：关上一格、开本格") {
        skeleton::SkeletonResult skeleton =
            skeleton_with({make_crop(1), make_crop(2), make_crop(3)});
        skeleton.meta.barlines.push_back(skeleton::BarlineMark{
            2, skeleton::BarlineKind::kRepeatBoth, skeleton::BarlineSide::kStart});
        skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{1, 3});
        const auto layout = assemble_for(skeleton, {1, 2, 3});
        REQUIRE(layout.ok());
        const auto& measures = layout.value().document.measures;
        REQUIRE(measures.size() == 3);
        CHECK(measures[0].repeat_close == 3);
        CHECK(measures[1].repeat_open);
        CHECK(measures[1].repeat_close == -1);
    }
}

TEST_CASE("writers assemble: 非法输入返回 E_WRITE", "[writers][assemble][error]") {
    SECTION("string_count 不在 4..7") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1)}, 3);
        const auto layout = assemble_for(skeleton, {1});
        REQUIRE_FALSE(layout.ok());
        CHECK(layout.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("tuning 长度不匹配") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1)});
        assemble::WriterMetadata value = make_metadata("T", "A", 4);
        value.tuning = {28, 33, 38};
        const auto layout = assemble::assemble_layout(skeleton, make_measures({1}), value);
        REQUIRE_FALSE(layout.ok());
    }
    SECTION("没有显示格") {
        skeleton::SkeletonResult skeleton = skeleton_with({});
        const auto layout = assemble_for(skeleton, {});
        REQUIRE_FALSE(layout.ok());
    }
    SECTION("显示格 index 非严格递增（顺序不可信）") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(2), make_crop(1)});
        const auto layout = assemble_for(skeleton, {2, 1});
        REQUIRE_FALSE(layout.ok());
        CHECK(layout.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("显示格 index<=0") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(0)});
        const auto layout = assemble_for(skeleton, {0});
        REQUIRE_FALSE(layout.ok());
    }
}

TEST_CASE("writers assemble: double/final 小节线落位（final 按 double）",
          "[writers][assemble][barline]") {
    skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1), make_crop(2), make_crop(3)});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{1, skeleton::BarlineKind::kDouble, skeleton::BarlineSide::kEnd});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{3, skeleton::BarlineKind::kFinal, skeleton::BarlineSide::kEnd});
    skeleton.meta.endings.push_back(skeleton::EndingMark{2, 2, 0}); // pass 不可读
    skeleton.meta.endings.push_back(skeleton::EndingMark{0, 1, 1}); // 范围非法

    const auto layout = assemble_for(skeleton, {1, 2, 3});
    REQUIRE(layout.ok());
    REQUIRE(layout.value().document.measures.size() == 3);
    CHECK(layout.value().document.measures[0].barline == assemble::BarlineStyle::kDouble);
    CHECK(layout.value().document.measures[2].barline == assemble::BarlineStyle::kFinal);
    CHECK_FALSE(has_lossy_code(layout.value(), "double_final_barline_dropped"));
    CHECK(has_lossy_code(layout.value(), "ending_pass_invalid"));
    CHECK(has_lossy_code(layout.value(), "ending_range_invalid"));
    CHECK(has_warning(layout.value(), "目标格式无独立 final 小节线"));
}

TEST_CASE("writers assemble: 末格/右缘反复开始不静默丢", "[writers][assemble][lossy]") {
    SECTION("末格右缘 kRepeatStart → repeat_open_lost") {
        skeleton::SkeletonResult skeleton =
            skeleton_with({make_crop(1), make_crop(2), make_crop(3)});
        skeleton.meta.barlines.push_back(skeleton::BarlineMark{
            3, skeleton::BarlineKind::kRepeatStart, skeleton::BarlineSide::kEnd});
        const auto layout = assemble_for(skeleton, {1, 2, 3});
        REQUIRE(layout.ok());
        CHECK(has_lossy_code(layout.value(), "repeat_open_lost"));
        CHECK(has_warning(layout.value(), "反复开始写到显示格 4"));
        for (const assemble::Measure& measure : layout.value().document.measures) {
            CHECK_FALSE(measure.repeat_open);
        }
    }
    SECTION("末格右缘 kRepeatBoth → 关本格 + repeat_open_lost") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1), make_crop(2)});
        skeleton.meta.barlines.push_back(skeleton::BarlineMark{
            2, skeleton::BarlineKind::kRepeatBoth, skeleton::BarlineSide::kEnd});
        skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{2, 3});
        const auto layout = assemble_for(skeleton, {1, 2});
        REQUIRE(layout.ok());
        CHECK(layout.value().document.measures[1].repeat_close == 3);
        CHECK(has_lossy_code(layout.value(), "repeat_open_lost"));
    }
}

TEST_CASE("writers assemble: 越界的反复结束/小节线/ending 不静默丢", "[writers][assemble][lossy]") {
    skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1), make_crop(2), make_crop(3)});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{5, skeleton::BarlineKind::kRepeatEnd, skeleton::BarlineSide::kEnd});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{4, skeleton::BarlineKind::kDouble, skeleton::BarlineSide::kEnd});
    skeleton.meta.endings.push_back(skeleton::EndingMark{2, 4, 1});

    const auto layout = assemble_for(skeleton, {1, 2, 3});
    REQUIRE(layout.ok());
    CHECK(has_lossy_code(layout.value(), "repeat_close_unmatched"));
    CHECK(has_lossy_code(layout.value(), "barline_unmatched"));
    CHECK(has_lossy_code(layout.value(), "ending_range_invalid"));
    // 界内部分照常落位：显示格 2/3 仍带 ending 位掩码。
    CHECK(layout.value().document.measures[1].repeat_alternative != 0);
    CHECK(layout.value().document.measures[2].repeat_alternative != 0);
    for (const assemble::Measure& measure : layout.value().document.measures) {
        CHECK(measure.repeat_close == -1);
        CHECK(measure.barline == assemble::BarlineStyle::kSingle);
    }
}

TEST_CASE("writers assemble: 缺拍号按 4/4 写出并标 lossy", "[writers][assemble][lossy]") {
    skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1), make_crop(2)});
    skeleton.meta.time_signatures.clear(); // skeleton 什么拍号都没读出来
    measure::MeasureResult measures = make_measures({1, 2});
    measures.cells[0].measure->time_beats = 0;
    measures.cells[0].measure->time_beat_type = 0;
    measures.cells[1].measure->time_beats = 0;
    measures.cells[1].measure->time_beat_type = 0;

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata("T", "A", 4));
    REQUIRE(layout.ok());
    for (const assemble::Measure& measure : layout.value().document.measures) {
        CHECK(measure.time_beats == 4);
        CHECK(measure.time_beat_type == 4);
    }
    CHECK(has_lossy_code(layout.value(), "time_signature_defaulted"));
    CHECK(has_warning(layout.value(), "缺少拍号"));
}

TEST_CASE("writers assemble: MeasureData 重复/多余标 lossy", "[writers][assemble][lossy]") {
    SECTION("重复 index 取第一份并标 lossy") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1)});
        measure::MeasureResult measures = make_measures({1, 1});
        measure::TabColumn column;
        column.x_ratio = 0.10f;
        measure::TabNote note;
        note.string = 1;
        note.fret = 3;
        column.notes.push_back(note);
        measures.cells[0].measure->columns.push_back(column);
        column.notes[0].fret = 7;
        measures.cells[1].measure->columns.push_back(column);
        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        CHECK(has_lossy_code(layout.value(), "measure_data_duplicate"));
        REQUIRE(layout.value().document.measures.size() == 1);
        const assemble::Measure& measure = layout.value().document.measures[0];
        REQUIRE(measure.beats.size() == 1);
        REQUIRE(measure.beats[0].notes.size() == 1);
        // 重复 index 时 beats 也来自第一份 cell，不再与装配取到不同份。
        CHECK(measure.beats[0].notes[0].fret == 3);
    }
    SECTION("没有对应显示格的 MeasureData 标 lossy") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1)});
        const auto layout = assemble_for(skeleton, {1, 5});
        REQUIRE(layout.ok());
        CHECK(has_lossy_code(layout.value(), "measure_data_unmatched"));
    }
}

TEST_CASE("writers rhythm: crop.time 不再覆盖 data/meta 有效拍号", "[writers][rhythm][time]") {
    SECTION("多小节休止按 MeasureData/meta 的 3/4 配平（crop 仍写 4/4）") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1, 3)});
        skeleton.meta.time_signatures = {skeleton::TimeSignature{1, 3, 4}};
        measure::MeasureResult measures = make_measures({1});
        measures.cells[0].measure->time_beats = 3;
        measures.cells[0].measure->time_beat_type = 4;

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        const auto& out = layout.value().document.measures;
        REQUIRE(out.size() == 3);
        for (const assemble::Measure& measure : out) {
            CHECK(measure.time_beats == 3);
            CHECK(measure.time_beat_type == 4);
            REQUIRE(measure.beats.size() == 1);
            CHECK(measure.beats[0].kind == assemble::BeatKind::kRest);
            // 3/4 = 2880 tick：附点二分休止；旧 crop.time=4/4 会写成全休止 3840。
            CHECK(measure.beats[0].duration == assemble::DurationValue::kHalf);
            CHECK(measure.beats[0].dotted);
        }
        CHECK_FALSE(has_lossy_code(layout.value(), "multi_rest_beat_unsupported"));
    }
    SECTION("整小节休止按 meta 的 6/8 配平（data.time=0，crop 仍写 4/4）") {
        skeleton::SkeletonResult skeleton = skeleton_with({make_crop(1)});
        skeleton.meta.time_signatures = {skeleton::TimeSignature{1, 6, 8}};
        measure::MeasureResult measures = full_bar_rest_measures();
        std::vector<measure::StaffSymbols> symbols = rest_symbols();

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata("T", "A", 4), symbols);
        REQUIRE(layout.ok());
        const assemble::Measure& measure = layout.value().document.measures.front();
        CHECK(measure.time_beats == 6);
        CHECK(measure.time_beat_type == 8);
        REQUIRE(measure.beats.size() == 1);
        CHECK(measure.beats[0].kind == assemble::BeatKind::kRest);
        // 6/8 = 2880 tick：附点二分休止；旧 collect_events 读 crop.time=4/4 会写成全休止。
        CHECK(measure.beats[0].duration == assemble::DurationValue::kHalf);
        CHECK(measure.beats[0].dotted);
        CHECK_FALSE(has_lossy_code(layout.value(), "time_signature_defaulted"));
    }
}

TEST_CASE("assemble: system 断行从 skeleton 派生、JSON 往返并校验", "[writers][assemble][layout]") {
    skeleton::SkeletonResult skeleton =
        skeleton_with({make_crop(1), make_crop(2, 3), make_crop(3), make_crop(4), make_crop(5)});
    skeleton::SystemLayout first;
    first.index = 1;
    skeleton.meta.systems.push_back(first);
    skeleton::SystemLayout second;
    second.index = 2;
    skeleton.meta.systems.push_back(second);
    skeleton.measures[0].system = 1;
    skeleton.measures[1].system = 1;
    for (std::size_t index = 2; index < skeleton.measures.size(); ++index) {
        skeleton.measures[index].system = 2;
    }

    const auto layout = assemble_for(skeleton, {1, 2, 3, 4, 5});
    REQUIRE(layout.ok());
    const assemble::ScoreDocument& document = layout.value().document;
    REQUIRE(document.measures.size() == 7); // 显示格 2 展开为 3 个物理小节
    CHECK(document.system_break_after == std::vector<int>{2});
    CHECK(assemble::validate_score(document).errors.empty());

    const auto parsed = assemble::from_json(assemble::to_json(document));
    REQUIRE(parsed.ok());
    CHECK(parsed.value().system_break_after == std::vector<int>{2});
    CHECK(assemble::validate_score(parsed.value()).errors.empty());

    // 没有可用 systems 时保持空，不猜断行。
    skeleton::SkeletonResult no_systems = skeleton_with({make_crop(1), make_crop(2)});
    const auto no_system_layout = assemble_for(no_systems, {1, 2});
    REQUIRE(no_system_layout.ok());
    CHECK(no_system_layout.value().document.system_break_after.empty());

    auto has_break_error = [](const assemble::ScoreValidation& validation) {
        for (const std::string& error : validation.errors) {
            if (error.find("system_break_after") != std::string::npos) {
                return true;
            }
        }
        return false;
    };
    assemble::ScoreDocument invalid = document;
    invalid.system_break_after = {2, 2};
    CHECK(has_break_error(assemble::validate_score(invalid)));
    invalid.system_break_after = {99};
    CHECK(has_break_error(assemble::validate_score(invalid)));
    invalid.system_break_after = {5}; // 末 system 后不能再断行
    CHECK(has_break_error(assemble::validate_score(invalid)));
}
