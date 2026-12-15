// writers 装配（非 beat 半部）：多小节展开、拍号/调号、反复/结尾、默认调弦与 warning。
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"
#include "writers.hpp"
#include "../../score_doc/rhythm_internal.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace writers = aiaomr::writers;
namespace detail = aiaomr::writers::detail;

using aiaomr::test_support::make_crop;
using aiaomr::test_support::make_measures;
using aiaomr::test_support::make_metadata;
using aiaomr::test_support::make_skeleton;

namespace {

bool has_warning(const writers::LayoutResult& layout, const std::string& needle) {
    for (const std::string& warning : layout.warnings) {
        if (warning.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool has_lossy(const writers::LayoutResult& layout, const std::string& code) {
    for (const writers::LossyReason& reason : layout.lossy_reasons) {
        if (reason.code == code) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("writers assemble: 多小节休止展开 + 默认调弦", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2, 3)};
    const measure::MeasureResult measures = make_measures({1, 2});

    const auto layout = writers::assemble_layout(skeleton, measures, make_metadata("T", "A", 4));
    REQUIRE(layout.ok());
    const writers::ScoreDocument& document = layout.value().document;
    CHECK(document.header.string_count == 4);
    const std::vector<int> expected_tuning{28, 33, 38, 43};
    CHECK(document.header.tuning == expected_tuning);
    REQUIRE(document.measures.size() == 4);
    CHECK(document.measures[0].source_index == 1);
    CHECK(document.measures[1].source_index == 2);
    CHECK(document.measures[2].source_index == 2);
    CHECK(document.measures[3].source_index == 2);
    CHECK(document.measures[3].index == 4);
    CHECK(has_warning(layout.value(), "标准贝斯调弦"));
}

TEST_CASE("writers assemble: staff-only 无 TAB 弦数时按 tuning 长度补", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(0);
    skeleton.measures = {make_crop(1)};
    const measure::MeasureResult measures = make_measures({1});

    writers::WriterMetadata metadata;
    metadata.title = "T";
    metadata.tuning = {28, 33, 38, 43};
    const auto layout = writers::assemble_layout(skeleton, measures, metadata);
    REQUIRE(layout.ok());
    CHECK(layout.value().document.header.string_count == 4);
    CHECK(has_warning(layout.value(), "tuning 长度"));
}

TEST_CASE("writers assemble: 拍号/调号变化 + 反复/结尾/导航 warning", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(5);
    skeleton.meta.time_signatures = {skeleton::TimeSignature{1, 4, 4},
                                     skeleton::TimeSignature{2, 3, 4}};
    skeleton.meta.key = skeleton::KeySignature{1, -2, true};
    skeleton.meta.key_changes.push_back(skeleton::KeySignature{2, 3, false});
    skeleton.meta.barlines.push_back(skeleton::BarlineMark{1, skeleton::BarlineKind::kRepeatStart,
                                                           skeleton::BarlineSide::kStart});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatEnd, skeleton::BarlineSide::kEnd});
    skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{2, 3});
    skeleton.meta.endings.push_back(skeleton::EndingMark{2, 2, 2});
    skeleton.meta.navigations.push_back(
        skeleton::NavigationMark{2, skeleton::NavigationKind::kSegno});
    skeleton.measures = {make_crop(1), make_crop(2)};

    measure::MeasureResult measures = make_measures({1, 2});
    measures.cells[1].measure->time_beats = 3;

    const auto layout = writers::assemble_layout(skeleton, measures, make_metadata("T", "A", 5));
    REQUIRE(layout.ok());
    const writers::ScoreDocument& document = layout.value().document;
    REQUIRE(document.measures.size() == 2);
    CHECK(document.measures[0].time_beats == 4);
    CHECK(document.measures[0].time_beat_type == 4);
    CHECK(document.measures[0].key_fifths == -2);
    CHECK(document.measures[0].key_major);
    CHECK(document.measures[0].repeat_open);
    CHECK(document.measures[1].time_beats == 3);
    CHECK(document.measures[1].key_fifths == 3);
    CHECK_FALSE(document.measures[1].key_major);
    CHECK(document.measures[1].repeat_close == 3);
    CHECK(document.measures[1].repeat_alternative == 2);
    CHECK(has_warning(layout.value(), "导航记号未写出"));
    // GP5 子集外结构不能只 warning：必须结构化标 lossy，strict 写层据此拒绝。
    CHECK(has_lossy(layout.value(), "navigation_dropped"));
    CHECK_FALSE(has_lossy(layout.value(), "time_signature_defaulted"));
}

TEST_CASE("writers assemble: 反复结束次数不可读按 x2 写出并标 lossy", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatEnd, skeleton::BarlineSide::kEnd});
    // 故意不填 repeat_counts：RepeatMark.times=0 表示“检出反复结束但次数不可读”。
    skeleton.measures = {make_crop(1), make_crop(2)};

    const auto layout =
        writers::assemble_layout(skeleton, make_measures({1, 2}), make_metadata("T", "A", 4));
    REQUIRE(layout.ok());
    REQUIRE(layout.value().document.measures.size() == 2);
    // 结构仍按 x2 写出，但不能静默：warning + 结构化 lossy，strict 会拒绝。
    CHECK(layout.value().document.measures[1].repeat_close == 2);
    CHECK(has_warning(layout.value(), "反复结束次数不可读"));
    CHECK(has_lossy(layout.value(), "repeat_count_defaulted"));
}

TEST_CASE("writers assemble: 多小节休止格里有音符时 warning", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1, 2)};
    measure::MeasureResult measures = make_measures({1});
    measures.cells[0].measure->columns.push_back(measure::TabColumn{});

    const auto layout = writers::assemble_layout(skeleton, measures, make_metadata("T", "A", 4));
    REQUIRE(layout.ok());
    CHECK(layout.value().document.measures.size() == 2);
    CHECK(has_warning(layout.value(), "多小节休止格里有 TAB 音符"));
}

TEST_CASE("writers assemble: kRepeatBoth 同时关/开", "[writers][assemble]") {
    SECTION("右缘：关本格、开下一格") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1), make_crop(2), make_crop(3)};
        skeleton.meta.barlines.push_back(skeleton::BarlineMark{
            2, skeleton::BarlineKind::kRepeatBoth, skeleton::BarlineSide::kEnd});
        skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{2, 2});
        const auto layout = writers::assemble_layout(skeleton, make_measures({1, 2, 3}),
                                                     make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        const auto& measures = layout.value().document.measures;
        REQUIRE(measures.size() == 3);
        CHECK(measures[1].repeat_close == 2);
        CHECK(measures[2].repeat_open);
    }
    SECTION("左缘：关上一格、开本格") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1), make_crop(2), make_crop(3)};
        skeleton.meta.barlines.push_back(skeleton::BarlineMark{
            2, skeleton::BarlineKind::kRepeatBoth, skeleton::BarlineSide::kStart});
        skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{1, 3});
        const auto layout = writers::assemble_layout(skeleton, make_measures({1, 2, 3}),
                                                     make_metadata("T", "A", 4));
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
        skeleton::SkeletonResult skeleton = make_skeleton(3);
        skeleton.measures = {make_crop(1)};
        const auto layout =
            writers::assemble_layout(skeleton, make_measures({1}), make_metadata("T", "A", 4));
        REQUIRE_FALSE(layout.ok());
        CHECK(layout.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("tuning 长度不匹配") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1)};
        writers::WriterMetadata value = make_metadata("T", "A", 4);
        value.tuning = {28, 33, 38};
        const auto layout = writers::assemble_layout(skeleton, make_measures({1}), value);
        REQUIRE_FALSE(layout.ok());
    }
    SECTION("没有显示格") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        const auto layout =
            writers::assemble_layout(skeleton, make_measures({}), make_metadata("T", "A", 4));
        REQUIRE_FALSE(layout.ok());
    }
    SECTION("显示格 index 非严格递增（顺序不可信）") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(2), make_crop(1)};
        const auto layout =
            writers::assemble_layout(skeleton, make_measures({2, 1}), make_metadata("T", "A", 4));
        REQUIRE_FALSE(layout.ok());
        CHECK(layout.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("显示格 index<=0") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(0)};
        const auto layout =
            writers::assemble_layout(skeleton, make_measures({0}), make_metadata("T", "A", 4));
        REQUIRE_FALSE(layout.ok());
    }
}

TEST_CASE("writers assemble: double/final 小节线落位（final 按 double）",
          "[writers][assemble][barline]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2), make_crop(3)};
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{1, skeleton::BarlineKind::kDouble, skeleton::BarlineSide::kEnd});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{3, skeleton::BarlineKind::kFinal, skeleton::BarlineSide::kEnd});
    skeleton.meta.endings.push_back(skeleton::EndingMark{2, 2, 0}); // pass 不可读
    skeleton.meta.endings.push_back(skeleton::EndingMark{0, 1, 1}); // 范围非法

    const auto layout =
        writers::assemble_layout(skeleton, make_measures({1, 2, 3}), make_metadata("T", "A", 4));
    REQUIRE(layout.ok());
    REQUIRE(layout.value().document.measures.size() == 3);
    CHECK(layout.value().document.measures[0].barline == writers::BarlineStyle::kDouble);
    CHECK(layout.value().document.measures[2].barline == writers::BarlineStyle::kFinal);
    CHECK_FALSE(has_lossy(layout.value(), "double_final_barline_dropped"));
    CHECK(has_lossy(layout.value(), "ending_pass_invalid"));
    CHECK(has_lossy(layout.value(), "ending_range_invalid"));
    CHECK(has_warning(layout.value(), "GP5 无独立 final 小节线"));
}

TEST_CASE("writers assemble: 末格/右缘反复开始不静默丢", "[writers][assemble][lossy]") {
    SECTION("末格右缘 kRepeatStart → repeat_open_lost") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1), make_crop(2), make_crop(3)};
        skeleton.meta.barlines.push_back(skeleton::BarlineMark{
            3, skeleton::BarlineKind::kRepeatStart, skeleton::BarlineSide::kEnd});
        const auto layout = writers::assemble_layout(skeleton, make_measures({1, 2, 3}),
                                                     make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        CHECK(has_lossy(layout.value(), "repeat_open_lost"));
        CHECK(has_warning(layout.value(), "反复开始写到显示格 4"));
        for (const writers::Measure& measure : layout.value().document.measures) {
            CHECK_FALSE(measure.repeat_open);
        }
    }
    SECTION("末格右缘 kRepeatBoth → 关本格 + repeat_open_lost") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1), make_crop(2)};
        skeleton.meta.barlines.push_back(skeleton::BarlineMark{
            2, skeleton::BarlineKind::kRepeatBoth, skeleton::BarlineSide::kEnd});
        skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{2, 3});
        const auto layout =
            writers::assemble_layout(skeleton, make_measures({1, 2}), make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        CHECK(layout.value().document.measures[1].repeat_close == 3);
        CHECK(has_lossy(layout.value(), "repeat_open_lost"));
    }
}

TEST_CASE("writers assemble: 缺拍号按 4/4 写出并标 lossy", "[writers][assemble][lossy]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.meta.time_signatures.clear(); // skeleton 什么拍号都没读出来
    skeleton.measures = {make_crop(1), make_crop(2)};
    measure::MeasureResult measures = make_measures({1, 2});
    measures.cells[0].measure->time_beats = 0;
    measures.cells[0].measure->time_beat_type = 0;
    measures.cells[1].measure->time_beats = 0;
    measures.cells[1].measure->time_beat_type = 0;

    const auto layout = writers::assemble_layout(skeleton, measures, make_metadata("T", "A", 4));
    REQUIRE(layout.ok());
    for (const writers::Measure& measure : layout.value().document.measures) {
        CHECK(measure.time_beats == 4);
        CHECK(measure.time_beat_type == 4);
    }
    CHECK(has_lossy(layout.value(), "time_signature_defaulted"));
    CHECK(has_warning(layout.value(), "缺少拍号"));
}

TEST_CASE("writers assemble: MeasureData 重复/多余标 lossy", "[writers][assemble][lossy]") {
    SECTION("重复 index 取第一份并标 lossy") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1)};
        const auto layout =
            writers::assemble_layout(skeleton, make_measures({1, 1}), make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        CHECK(has_lossy(layout.value(), "measure_data_duplicate"));
        CHECK(layout.value().document.measures.size() == 1);
    }
    SECTION("没有对应显示格的 MeasureData 标 lossy") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1)};
        const auto layout =
            writers::assemble_layout(skeleton, make_measures({1, 5}), make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        CHECK(has_lossy(layout.value(), "measure_data_unmatched"));
    }
}

TEST_CASE("writers assemble: tempo 缺省 warning 但不算 lossy", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1)};
    SECTION("未提供 tempo → 120 + warning（不是 lossy）") {
        const auto layout =
            writers::assemble_layout(skeleton, make_measures({1}), make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        CHECK(layout.value().document.header.tempo == 120);
        CHECK(has_warning(layout.value(), "tempo 未提供"));
        CHECK_FALSE(has_lossy(layout.value(), "tempo_defaulted"));
    }
    SECTION("显式 tempo 直接使用") {
        writers::WriterMetadata value = make_metadata("T", "A", 4);
        value.tempo = 96;
        const auto layout = writers::assemble_layout(skeleton, make_measures({1}), value);
        REQUIRE(layout.ok());
        CHECK(layout.value().document.header.tempo == 96);
        CHECK_FALSE(has_warning(layout.value(), "tempo 未提供"));
    }
}

TEST_CASE("writers assemble: 反复结束次数不可读按 x2 写出", "[writers][assemble][repeat]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2)};
    skeleton.meta.barlines.push_back(skeleton::BarlineMark{1, skeleton::BarlineKind::kRepeatStart,
                                                           skeleton::BarlineSide::kStart});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatEnd, skeleton::BarlineSide::kEnd});
    // 没有 repeat_counts：反复结束已检出，但 xN 次数读不出。

    const auto layout =
        writers::assemble_layout(skeleton, make_measures({1, 2}), make_metadata("T", "A", 4));
    REQUIRE(layout.ok());
    REQUIRE(layout.value().document.measures.size() == 2);
    CHECK(layout.value().document.measures[1].repeat_close == 2);
    CHECK_FALSE(has_lossy(layout.value(), "repeat_close_invalid"));
    CHECK(has_warning(layout.value(), "反复结束次数不可读"));
}

TEST_CASE("writers time signature: effective 单源 data→meta→声明默认 4/4", "[writers][time]") {
    skeleton::ScoreMeta meta;
    meta.time_signatures = {skeleton::TimeSignature{1, 7, 8}, skeleton::TimeSignature{3, 5, 4}};
    measure::MeasureData data;
    data.time_beats = 5;
    data.time_beat_type = 4;
    detail::EffectiveTimeSignature time = detail::effective_time_signature(meta, &data, 2);
    CHECK(time.beats == 5);
    CHECK(time.beat_type == 4);
    CHECK_FALSE(time.defaulted);

    data.time_beats = 0;
    data.time_beat_type = 0;
    time = detail::effective_time_signature(meta, &data, 2);
    CHECK(time.beats == 7);
    CHECK(time.beat_type == 8);
    CHECK_FALSE(time.defaulted);
    time = detail::effective_time_signature(meta, &data, 3);
    CHECK(time.beats == 5);
    CHECK(time.beat_type == 4);

    skeleton::ScoreMeta empty;
    time = detail::effective_time_signature(empty, nullptr, 1);
    CHECK(time.beats == 4);
    CHECK(time.beat_type == 4);
    CHECK(time.defaulted);
    CHECK(detail::bar_ticks_for_time(detail::EffectiveTimeSignature{7, 8, false}) == 3360);
    CHECK(detail::bar_ticks_for_time(detail::EffectiveTimeSignature{5, 4, false}) == 4800);
    CHECK(detail::bar_ticks_for_time(detail::EffectiveTimeSignature{4, 4, true}) == 3840);
    // 无法用整数 tick 表达的拍号（3840 不能被 7 整除）退回声明的 4/4 默认，不写 0 tick。
    CHECK(detail::bar_ticks_for_time(detail::EffectiveTimeSignature{3, 7, false}) == 3840);
}

TEST_CASE("writers rhythm: crop.time 不再覆盖 data/meta 有效拍号", "[writers][rhythm][time]") {
    SECTION("多小节休止按 MeasureData/meta 的 3/4 配平（crop 仍写 4/4）") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.meta.time_signatures = {skeleton::TimeSignature{1, 3, 4}};
        skeleton.measures = {make_crop(1, 3)};
        measure::MeasureResult measures = make_measures({1});
        measures.cells[0].measure->time_beats = 3;
        measures.cells[0].measure->time_beat_type = 4;

        const auto layout =
            writers::assemble_layout(skeleton, measures, make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        const auto& out = layout.value().document.measures;
        REQUIRE(out.size() == 3);
        for (const writers::Measure& measure : out) {
            CHECK(measure.time_beats == 3);
            CHECK(measure.time_beat_type == 4);
            REQUIRE(measure.beats.size() == 1);
            CHECK(measure.beats[0].kind == writers::BeatKind::kRest);
            // 3/4 = 2880 tick：附点二分休止；旧 crop.time=4/4 会写成全休止 3840。
            CHECK(measure.beats[0].duration == writers::DurationValue::kHalf);
            CHECK(measure.beats[0].dotted);
        }
        CHECK_FALSE(has_lossy(layout.value(), "multi_rest_beat_unsupported"));
    }
    SECTION("整小节休止按 meta 的 6/8 配平（data.time=0，crop 仍写 4/4）") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.meta.time_signatures = {skeleton::TimeSignature{1, 6, 8}};
        skeleton.measures = {make_crop(1)};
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
        std::vector<measure::StaffSymbols> symbols(1);
        symbols[0].index = 1;

        const auto layout =
            writers::assemble_layout(skeleton, measures, make_metadata("T", "A", 4), symbols);
        REQUIRE(layout.ok());
        const writers::Measure& measure = layout.value().document.measures.front();
        CHECK(measure.time_beats == 6);
        CHECK(measure.time_beat_type == 8);
        REQUIRE(measure.beats.size() == 1);
        CHECK(measure.beats[0].kind == writers::BeatKind::kRest);
        // 6/8 = 2880 tick：附点二分休止；旧 collect_events 读 crop.time=4/4 会写成全休止。
        CHECK(measure.beats[0].duration == writers::DurationValue::kHalf);
        CHECK(measure.beats[0].dotted);
        CHECK_FALSE(has_lossy(layout.value(), "time_signature_defaulted"));
    }
}

TEST_CASE("writers rhythm: 缺拍号默认 4/4 的多小节/整小节休止与 lossy", "[writers][rhythm][time]") {
    SECTION("多小节休止按声明默认 4/4 配平") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.meta.time_signatures.clear();
        skeleton.measures = {make_crop(1, 2)};
        skeleton.measures[0].time_beats = 0;
        skeleton.measures[0].time_beat_type = 0;
        measure::MeasureResult measures = make_measures({1});
        measures.cells[0].measure->time_beats = 0;
        measures.cells[0].measure->time_beat_type = 0;

        const auto layout =
            writers::assemble_layout(skeleton, measures, make_metadata("T", "A", 4));
        REQUIRE(layout.ok());
        const auto& out = layout.value().document.measures;
        REQUIRE(out.size() == 2);
        for (const writers::Measure& measure : out) {
            CHECK(measure.time_beats == 4);
            CHECK(measure.time_beat_type == 4);
            REQUIRE(measure.beats.size() == 1);
            CHECK(measure.beats[0].duration == writers::DurationValue::kWhole);
        }
        CHECK(has_lossy(layout.value(), "time_signature_defaulted"));
        CHECK(has_warning(layout.value(), "缺少拍号"));
    }
    SECTION("整小节休止按声明默认 4/4 配平") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.meta.time_signatures.clear();
        skeleton.measures = {make_crop(1)};
        skeleton.measures[0].time_beats = 0;
        skeleton.measures[0].time_beat_type = 0;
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
        std::vector<measure::StaffSymbols> symbols(1);
        symbols[0].index = 1;

        const auto layout =
            writers::assemble_layout(skeleton, measures, make_metadata("T", "A", 4), symbols);
        REQUIRE(layout.ok());
        const writers::Measure& measure = layout.value().document.measures.front();
        REQUIRE(measure.beats.size() == 1);
        CHECK(measure.beats[0].kind == writers::BeatKind::kRest);
        CHECK(measure.beats[0].duration == writers::DurationValue::kWhole);
        CHECK(has_lossy(layout.value(), "time_signature_defaulted"));
    }
}
