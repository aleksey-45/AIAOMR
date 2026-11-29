// writers 装配（非 beat 半部）：多小节展开、拍号/调号、反复/结尾、默认调弦与 warning。
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "catch_amalgamated.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace writers = aiaomr::writers;

namespace {

skeleton::SkeletonResult make_skeleton(int string_count = 4) {
    skeleton::SkeletonResult result;
    result.meta.string_count = string_count;
    result.meta.clef = skeleton::Clef::kBass;
    result.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    return result;
}

skeleton::MeasureCrop make_crop(int index, int multi_rest_count = 1) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.multi_rest_count = multi_rest_count;
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    return crop;
}

measure::MeasureResult make_measures(std::vector<int> indices) {
    measure::MeasureResult result;
    for (const int index : indices) {
        measure::MeasureData data;
        data.index = index;
        data.time_beats = 4;
        data.time_beat_type = 4;
        result.measures.push_back(data);
    }
    return result;
}

writers::WriterMetadata metadata(int string_count = 4) {
    writers::WriterMetadata value;
    value.title = "T";
    value.artist = "A";
    if (string_count != 4) {
        value.tuning = {23, 28, 33, 38, 43};
    }
    return value;
}

bool has_warning(const writers::LayoutResult& layout, const std::string& needle) {
    for (const std::string& warning : layout.warnings) {
        if (warning.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("writers assemble: 多小节休止展开 + 默认调弦", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1), make_crop(2, 3)};
    const measure::MeasureResult measures = make_measures({1, 2});

    const auto layout = writers::assemble_layout(skeleton, measures, metadata(4));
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

TEST_CASE("writers assemble: 拍号/调号变化 + 反复/结尾/导航 warning",
          "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(5);
    skeleton.meta.time_signatures = {skeleton::TimeSignature{1, 4, 4},
                                     skeleton::TimeSignature{2, 3, 4}};
    skeleton.meta.key = skeleton::KeySignature{1, -2, true};
    skeleton.meta.key_changes.push_back(skeleton::KeySignature{2, 3, false});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{1, skeleton::BarlineKind::kRepeatStart,
                              skeleton::BarlineSide::kStart});
    skeleton.meta.barlines.push_back(
        skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatEnd,
                              skeleton::BarlineSide::kEnd});
    skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{2, 3});
    skeleton.meta.endings.push_back(skeleton::EndingMark{2, 2, 2});
    skeleton.meta.navigations.push_back(
        skeleton::NavigationMark{2, skeleton::NavigationKind::kSegno});
    skeleton.measures = {make_crop(1), make_crop(2)};

    measure::MeasureResult measures = make_measures({1, 2});
    measures.measures[1].time_beats = 3;

    const auto layout = writers::assemble_layout(skeleton, measures, metadata(5));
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
}

TEST_CASE("writers assemble: 多小节休止格里有音符时 warning", "[writers][assemble]") {
    skeleton::SkeletonResult skeleton = make_skeleton(4);
    skeleton.measures = {make_crop(1, 2)};
    measure::MeasureResult measures = make_measures({1});
    measures.measures[0].columns.push_back(measure::TabColumn{});

    const auto layout = writers::assemble_layout(skeleton, measures, metadata(4));
    REQUIRE(layout.ok());
    CHECK(layout.value().document.measures.size() == 2);
    CHECK(has_warning(layout.value(), "多小节休止格里有 TAB 音符"));
}

TEST_CASE("writers assemble: kRepeatBoth 同时关/开", "[writers][assemble]") {
    SECTION("右缘：关本格、开下一格") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1), make_crop(2), make_crop(3)};
        skeleton.meta.barlines.push_back(
            skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatBoth,
                                  skeleton::BarlineSide::kEnd});
        skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{2, 2});
        const auto layout = writers::assemble_layout(skeleton, make_measures({1, 2, 3}),
                                                     metadata(4));
        REQUIRE(layout.ok());
        const auto& measures = layout.value().document.measures;
        REQUIRE(measures.size() == 3);
        CHECK(measures[1].repeat_close == 2);
        CHECK(measures[2].repeat_open);
    }
    SECTION("左缘：关上一格、开本格") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1), make_crop(2), make_crop(3)};
        skeleton.meta.barlines.push_back(
            skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatBoth,
                                  skeleton::BarlineSide::kStart});
        skeleton.meta.repeat_counts.push_back(skeleton::RepeatMark{1, 3});
        const auto layout = writers::assemble_layout(skeleton, make_measures({1, 2, 3}),
                                                     metadata(4));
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
        const auto layout = writers::assemble_layout(skeleton, make_measures({1}), metadata(4));
        REQUIRE_FALSE(layout.ok());
        CHECK(layout.error().code == common::ErrorCode::kWriteFailed);
    }
    SECTION("tuning 长度不匹配") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        skeleton.measures = {make_crop(1)};
        writers::WriterMetadata value = metadata(4);
        value.tuning = {28, 33, 38};
        const auto layout = writers::assemble_layout(skeleton, make_measures({1}), value);
        REQUIRE_FALSE(layout.ok());
    }
    SECTION("没有显示格") {
        skeleton::SkeletonResult skeleton = make_skeleton(4);
        const auto layout = writers::assemble_layout(skeleton, make_measures({}), metadata(4));
        REQUIRE_FALSE(layout.ok());
    }
}
