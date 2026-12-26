// writers P0-2：tie 链状态机（跨小节/休止/空拍/dead/和弦局部/无符干）；写层 validate 见
// validate_tie_test.cpp。
#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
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

assemble::WriterMetadata make_metadata() {
    assemble::WriterMetadata metadata;
    metadata.title = "Tie";
    metadata.tempo = 120;
    return metadata;
}

const assemble::Note* find_note(const assemble::Beat& beat, int string) {
    for (const assemble::Note& note : beat.notes) {
        if (note.string == string) {
            return &note;
        }
    }
    return nullptr;
}

measure::NoteHead head_on_line(float cx, int line_index) {
    measure::NoteHead head;
    head.cx = cx;
    head.cy = 86.0f;
    head.box = common::Rect{static_cast<int>(cx) - 10, 80, 20, 12};
    head.line_index = line_index;
    head.position = measure::NoteHeadPosition::kOnLine;
    head.fill = measure::NoteHeadFill::kFilled;
    return head;
}

// 低音谱号：最下线（line 4）= G2 谱写 → 发声音高 31；线 3 = B2 → 35；线 2 = D3 → 38。
measure::NoteHead head_in_space(float cx, int space_index) {
    measure::NoteHead head = head_on_line(cx, -1);
    head.space_index = space_index;
    head.position = measure::NoteHeadPosition::kInSpace;
    return head;
}

measure::Stem make_stem_of(std::vector<int> head_indices, int beam_layers = 0) {
    measure::Stem stem;
    stem.beam_layers = beam_layers;
    stem.flag_hooks = 0;
    stem.notehead_indices = std::move(head_indices);
    return stem;
}

measure::TabNote tab_note(int string, int fret, bool tied = false, bool mute = false) {
    measure::TabNote note;
    note.string = string;
    note.fret = fret;
    note.tied = tied;
    note.mute = mute;
    return note;
}

measure::TabColumn tab_column(float x_ratio, std::vector<measure::TabNote> notes) {
    measure::TabColumn column;
    column.x_ratio = x_ratio;
    column.notes = std::move(notes);
    return column;
}

measure::ConnectorMark tie_arc(int from_head, int to_head) {
    measure::ConnectorMark connector;
    connector.kind = "tie";
    connector.from_head = from_head;
    connector.to_head = to_head;
    return connector;
}

measure::StaffSymbols make_symbols(int index, std::vector<measure::NoteHead> noteheads,
                                   std::vector<measure::Stem> stems,
                                   std::vector<measure::ConnectorMark> connectors = {}) {
    measure::StaffSymbols symbols;
    symbols.index = index;
    symbols.noteheads = std::move(noteheads);
    symbols.stems = std::move(stems);
    symbols.connectors = std::move(connectors);
    return symbols;
}

measure::RestData quarter_rest() {
    measure::RestData rests;
    rests.index = 1;
    measure::StaffRest rest;
    rest.kind = measure::RestKind::kQuarter;
    rest.box = common::Rect{130, 90, 20, 10}; // 页面 x = 130 + 10 = 140
    rests.rests.push_back(rest);
    return rests;
}

measure::MeasureCell make_cell(int index, std::vector<measure::TabColumn> columns) {
    measure::MeasureCell cell;
    measure::MeasureData data;
    data.index = index;
    data.time_beats = 4;
    data.time_beat_type = 4;
    data.columns = std::move(columns);
    cell.measure = std::move(data);
    return cell;
}

skeleton::SkeletonResult make_tie_skeleton(std::vector<skeleton::MeasureCrop> crops,
                                           bool bass_clef = true) {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    if (bass_clef) {
        skeleton.meta.clef = skeleton::Clef::kBass;
    }
    skeleton.measures = std::move(crops);
    return skeleton;
}

} // namespace

TEST_CASE("writers rhythm: 跨小节 tie 跨相邻格延续（night_dancer 风格）",
          "[writers][rhythm][tie]") {
    skeleton::SkeletonResult skeleton = make_tie_skeleton({make_crop(1), make_crop(2)});
    // 第 1 格末拍 = string1 fret5（音高 33 = A1）；第 2 格首列印 (5) 且弧挂在首符头。
    measure::StaffSymbols first =
        make_symbols(1, {head_on_line(40.0f, 4), head_in_space(240.0f, 3)},
                     {make_stem_of({0}), make_stem_of({1})});
    measure::StaffSymbols second =
        make_symbols(2, {head_in_space(40.0f, 3), head_on_line(240.0f, 3)},
                     {make_stem_of({0}), make_stem_of({1})}, {tie_arc(-1, 0)});
    measure::MeasureResult measures;
    measures.cells = {
        make_cell(1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(1, 5)})}),
        make_cell(2,
                  {tab_column(0.10f, {tab_note(1, 5, true)}), tab_column(0.60f, {tab_note(1, 7)})}),
    };

    const auto layout =
        assemble::assemble_layout(skeleton, measures, make_metadata(), {first, second});
    REQUIRE(layout.ok());
    const auto& out = layout.value().document.measures;
    REQUIRE(out.size() == 2);
    REQUIRE(out[0].beats.size() == 2);
    REQUIRE(out[1].beats.size() == 2);
    const assemble::Note* before = find_note(out[0].beats[1], 1);
    REQUIRE(before != nullptr);
    CHECK(before->kind == assemble::NoteKind::kNormal);
    const assemble::Note* tied = find_note(out[1].beats[0], 1);
    REQUIRE(tied != nullptr);
    // 第 2 格首拍接上一格末音：同弦同品 + tie，不再因每格清状态而丢链。
    CHECK(tied->kind == assemble::NoteKind::kTie);
    CHECK(tied->fret == 5);
    const assemble::Note* after = find_note(out[1].beats[1], 1);
    REQUIRE(after != nullptr);
    CHECK(after->kind == assemble::NoteKind::kNormal);
    CHECK_FALSE(has_lossy_code(layout.value(), "tie_dropped"));
}

TEST_CASE("writers rhythm: 和弦局部 tie 只延续被连的弦", "[writers][rhythm][tie]") {
    skeleton::SkeletonResult skeleton = make_tie_skeleton({make_crop(1)});
    // 两拍和弦：s1 f3（音高 31）+ s2 f5（音高 38）；弧只连第一拍 -> 第二拍的 s1。
    measure::StaffSymbols symbols =
        make_symbols(1,
                     {head_on_line(40.0f, 4), head_on_line(40.0f, 2), head_on_line(240.0f, 4),
                      head_on_line(240.0f, 2)},
                     {make_stem_of({0, 1}), make_stem_of({2, 3})}, {tie_arc(0, 2)});
    measure::TabNote tied = tab_note(1, 3, true);
    tied.slide_in = measure::SlideKind::kIntoFromBelow;
    measure::MeasureResult measures;
    measures.cells = {make_cell(1, {tab_column(0.10f, {tab_note(1, 3), tab_note(2, 5)}),
                                    tab_column(0.60f, {tied, tab_note(2, 5)})})};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
    REQUIRE(layout.ok());
    const auto& out = layout.value().document.measures;
    REQUIRE(out.size() == 1);
    REQUIRE(out[0].beats.size() == 2);
    const assemble::Note* first_low = find_note(out[0].beats[0], 1);
    const assemble::Note* first_high = find_note(out[0].beats[0], 2);
    REQUIRE(first_low != nullptr);
    REQUIRE(first_high != nullptr);
    CHECK(first_low->kind == assemble::NoteKind::kNormal);
    CHECK(first_high->kind == assemble::NoteKind::kNormal);
    const assemble::Note* second_low = find_note(out[0].beats[1], 1);
    const assemble::Note* second_high = find_note(out[0].beats[1], 2);
    REQUIRE(second_low != nullptr);
    REQUIRE(second_high != nullptr);
    // 只有被弧连到的 s1 延续；同拍 s2 即使与前拍同弦同品也是重新弹响。
    CHECK(second_low->kind == assemble::NoteKind::kTie);
    CHECK(second_low->fret == 3);
    CHECK(second_low->slides.empty());
    CHECK(second_high->kind == assemble::NoteKind::kNormal);
    CHECK(second_high->fret == 5);
    CHECK_FALSE(has_lossy_code(layout.value(), "tie_dropped"));
}

TEST_CASE("writers rhythm: 休止后的 tie 不能接休止之前的音", "[writers][rhythm][tie]") {
    skeleton::SkeletonResult skeleton = make_tie_skeleton({make_crop(1)});
    measure::StaffSymbols symbols =
        make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 4)},
                     {make_stem_of({0}), make_stem_of({1})}, {tie_arc(0, 1)});
    measure::MeasureCell cell = make_cell(
        1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(1, 3, true)})});
    cell.rests = quarter_rest();
    measure::MeasureResult measures;
    measures.cells = {std::move(cell)};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
    REQUIRE(layout.ok());
    const auto& out = layout.value().document.measures;
    REQUIRE(out.size() == 1);
    REQUIRE(out[0].beats.size() == 3);
    CHECK(out[0].beats[0].kind == assemble::BeatKind::kNormal);
    CHECK(out[0].beats[1].kind == assemble::BeatKind::kRest);
    const assemble::Note* after_rest = find_note(out[0].beats[2], 1);
    REQUIRE(after_rest != nullptr);
    // 休止清空前驱状态：tie 降为普通音并记 lossy，不写成跨休止的坏 tie。
    CHECK(after_rest->kind == assemble::NoteKind::kNormal);
    CHECK(after_rest->fret == 3);
    CHECK(has_lossy_code(layout.value(), "tie_dropped"));
}

TEST_CASE("writers rhythm: 上一格以休止结尾时跨小节 tie 断开", "[writers][rhythm][tie]") {
    skeleton::SkeletonResult skeleton = make_tie_skeleton({make_crop(1), make_crop(2)});
    measure::StaffSymbols first = make_symbols(1, {head_on_line(40.0f, 4)}, {make_stem_of({0})});
    measure::MeasureCell cell1 = make_cell(1, {tab_column(0.10f, {tab_note(1, 3)})});
    cell1.rests = quarter_rest();
    measure::StaffSymbols second =
        make_symbols(2, {head_on_line(40.0f, 4)}, {make_stem_of({0})}, {tie_arc(-1, 0)});
    measure::MeasureResult measures;
    measures.cells = {std::move(cell1), make_cell(2, {tab_column(0.10f, {tab_note(1, 3, true)})})};

    const auto layout =
        assemble::assemble_layout(skeleton, measures, make_metadata(), {first, second});
    REQUIRE(layout.ok());
    const auto& out = layout.value().document.measures;
    REQUIRE(out.size() == 2);
    REQUIRE(out[0].beats.size() == 2);
    CHECK(out[0].beats[1].kind == assemble::BeatKind::kRest);
    REQUIRE(out[1].beats.size() == 1);
    const assemble::Note* tied = find_note(out[1].beats[0], 1);
    REQUIRE(tied != nullptr);
    CHECK(tied->kind == assemble::NoteKind::kNormal);
    CHECK(has_lossy_code(layout.value(), "tie_dropped"));
}

TEST_CASE("writers rhythm: dead 音不能作为 tie 前驱", "[writers][rhythm][tie]") {
    skeleton::SkeletonResult skeleton = make_tie_skeleton({make_crop(1)});
    // 后拍符头 = 下加一线 E2（发声音高 28 = string1 空弦），与前拍死音同品 0。
    measure::StaffSymbols symbols =
        make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 5)},
                     {make_stem_of({0}), make_stem_of({1})}, {tie_arc(0, 1)});
    measure::MeasureResult measures;
    // 前拍是死音（string1 fret0），后拍是 open string 的括号音 (0)：旧逻辑会按同品 0 接成 tie。
    measures.cells = {make_cell(1, {tab_column(0.10f, {tab_note(1, 0, false, true)}),
                                    tab_column(0.60f, {tab_note(1, 0, true)})})};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
    REQUIRE(layout.ok());
    const auto& out = layout.value().document.measures;
    REQUIRE(out.size() == 1);
    REQUIRE(out[0].beats.size() == 2);
    const assemble::Note* dead = find_note(out[0].beats[0], 1);
    const assemble::Note* after_dead = find_note(out[0].beats[1], 1);
    REQUIRE(dead != nullptr);
    REQUIRE(after_dead != nullptr);
    CHECK(dead->kind == assemble::NoteKind::kDead);
    CHECK(after_dead->kind == assemble::NoteKind::kNormal);
    CHECK(after_dead->fret == 0);
    CHECK(has_lossy_code(layout.value(), "tie_dropped"));
}

TEST_CASE("writers rhythm: 空拍之后的 tie 不能接空拍之前的音", "[writers][rhythm][tie]") {
    skeleton::SkeletonResult skeleton = make_tie_skeleton({make_crop(1)}, false);
    // 不放谱号/调号：中间符头音高不可判 → kEmpty 空拍。
    measure::StaffSymbols symbols =
        make_symbols(1, {head_on_line(40.0f, 4), head_on_line(140.0f, 4), head_on_line(240.0f, 4)},
                     {make_stem_of({0}), make_stem_of({1}), make_stem_of({2})}, {tie_arc(0, 2)});
    measure::MeasureResult measures;
    measures.cells = {make_cell(
        1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(1, 3, true)})})};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
    REQUIRE(layout.ok());
    const auto& out = layout.value().document.measures;
    REQUIRE(out.size() == 1);
    REQUIRE(out[0].beats.size() == 3);
    CHECK(out[0].beats[0].kind == assemble::BeatKind::kNormal);
    CHECK(out[0].beats[1].kind == assemble::BeatKind::kEmpty);
    const assemble::Note* after_empty = find_note(out[0].beats[2], 1);
    REQUIRE(after_empty != nullptr);
    CHECK(after_empty->kind == assemble::NoteKind::kNormal);
    CHECK(has_lossy_code(layout.value(), "tie_dropped"));
}

TEST_CASE("writers rhythm: 下一格首个非休止事件之后不得再接上一格", "[writers][rhythm][tie]") {
    skeleton::SkeletonResult skeleton = make_tie_skeleton({make_crop(1), make_crop(2)});
    measure::StaffSymbols first =
        make_symbols(1, {head_on_line(40.0f, 4), head_in_space(240.0f, 3)},
                     {make_stem_of({0}), make_stem_of({1})});
    // 第 2 格首拍是 s2 f5（重新弹响），第二拍才出现连到上一格 s1 f5 的弧。
    measure::StaffSymbols second =
        make_symbols(2, {head_on_line(40.0f, 2), head_in_space(240.0f, 3)},
                     {make_stem_of({0}), make_stem_of({1})}, {tie_arc(-1, 1)});
    measure::MeasureResult measures;
    measures.cells = {
        make_cell(1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(1, 5)})}),
        make_cell(2,
                  {tab_column(0.10f, {tab_note(2, 5)}), tab_column(0.60f, {tab_note(1, 5, true)})}),
    };

    const auto layout =
        assemble::assemble_layout(skeleton, measures, make_metadata(), {first, second});
    REQUIRE(layout.ok());
    const auto& out = layout.value().document.measures;
    REQUIRE(out.size() == 2);
    REQUIRE(out[1].beats.size() == 2);
    const assemble::Note* first_beat = find_note(out[1].beats[0], 2);
    REQUIRE(first_beat != nullptr);
    CHECK(first_beat->kind == assemble::NoteKind::kNormal);
    const assemble::Note* late = find_note(out[1].beats[1], 1);
    REQUIRE(late != nullptr);
    // 上一格状态只留给下一格的首个非休止事件；首拍不是 tie，第二拍就不能再接上一格。
    CHECK(late->kind == assemble::NoteKind::kNormal);
    CHECK(has_lossy_code(layout.value(), "tie_dropped"));
}

TEST_CASE("writers rhythm: 第二声部跨小节 tie 不丢链", "[writers][rhythm][tie][voice]") {
    skeleton::SkeletonResult skeleton = make_tie_skeleton({make_crop(1), make_crop(2)});
    // 同 x 两个符干（up=voice0 / down=voice1）才构成并行声部；两格同构，每声部两个二分音符
    // 正好满小节（不触发补起始休止的候选路径）。第 2 格 voice1 首音挂跨格 tie。
    const auto hollow_on_line = [](float cx, int line) {
        measure::NoteHead head = head_on_line(cx, line);
        head.fill = measure::NoteHeadFill::kHollow;
        return head;
    };
    const auto hollow_in_space = [](float cx, int space) {
        measure::NoteHead head = head_in_space(cx, space);
        head.fill = measure::NoteHeadFill::kHollow;
        return head;
    };
    const auto cell_symbols = [&](int index, bool tie_into_voice1) {
        measure::Stem up_a = make_stem_of({0});
        up_a.up = true;
        measure::Stem down_a = make_stem_of({1});
        measure::Stem up_b = make_stem_of({2});
        up_b.up = true;
        measure::Stem down_b = make_stem_of({3});
        std::vector<measure::ConnectorMark> connectors;
        if (tie_into_voice1) {
            connectors.push_back(tie_arc(-1, 1));
        }
        return make_symbols(index,
                            {hollow_on_line(40.0f, 4), hollow_in_space(40.0f, 3),
                             hollow_on_line(240.0f, 4), hollow_in_space(240.0f, 3)},
                            {up_a, down_a, up_b, down_b}, connectors);
    };
    measure::MeasureResult measures;
    measures.cells = {make_cell(1, {}), make_cell(2, {})};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(),
                                                  {cell_symbols(1, false), cell_symbols(2, true)});
    REQUIRE(layout.ok());
    const auto& out = layout.value().document.measures;
    REQUIRE(out.size() == 2);
    const assemble::Beat* first_voice1 = nullptr;
    for (const assemble::Beat& beat : out[1].beats) {
        if (beat.voice == 1 && !beat.notes.empty()) {
            first_voice1 = &beat;
            break;
        }
    }
    REQUIRE(first_voice1 != nullptr);
    // voice1 的跨格前驱来自上一格 voice1 的末音，而不是 voice0（修复前只有 voice0 携带状态）。
    CHECK(first_voice1->notes.front().kind == assemble::NoteKind::kTie);
    CHECK_FALSE(has_lossy_code(layout.value(), "tie_dropped"));
}
