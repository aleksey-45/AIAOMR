// writers P3：measure 融合出的 slide_pairs（legato/shift）→ 起点音记 SlideKind；
// 目标校验/降级（缺同弦目标、错品、错弦、跨休止/空拍/同弦事件、歧义、tie 冲突）。
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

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

skeleton::MeasureCrop make_crop(int index) {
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
    crop.multi_rest_count = 1;
    return crop;
}

assemble::WriterMetadata make_metadata() {
    assemble::WriterMetadata metadata;
    metadata.title = "Slide";
    metadata.tempo = 120;
    return metadata;
}

// 低音谱号：线 4=G2→31(s1 f3)，线 3=B2→35，线 2=D3→38；间 3=A2→33(s1 f5)。
measure::NoteHead head_on_line(float cx, int line_index) {
    measure::NoteHead head;
    head.cx = cx;
    head.cy = 86.0f;
    head.box = common::Rect{static_cast<int>(cx) - 10, 80, 20, 12};
    head.line_index = line_index;
    head.space_index = -1;
    head.position = measure::NoteHeadPosition::kOnLine;
    head.fill = measure::NoteHeadFill::kFilled;
    return head;
}

measure::NoteHead head_in_space(float cx, int space_index) {
    measure::NoteHead head = head_on_line(cx, -1);
    head.space_index = space_index;
    head.position = measure::NoteHeadPosition::kInSpace;
    return head;
}

measure::Stem make_stem_of(std::vector<int> head_indices) {
    measure::Stem stem;
    stem.beam_layers = 0;
    stem.flag_hooks = 0;
    stem.notehead_indices = std::move(head_indices);
    return stem;
}

measure::TabNote tab_note(int string, int fret, bool tied = false) {
    measure::TabNote note;
    note.string = string;
    note.fret = fret;
    note.tied = tied;
    return note;
}

measure::TabColumn tab_column(float x_ratio, std::vector<measure::TabNote> notes) {
    measure::TabColumn column;
    column.x_ratio = x_ratio;
    column.notes = std::move(notes);
    return column;
}

measure::StaffSlidePair pair_slide(int from_head, int to_head, bool legato) {
    measure::StaffSlidePair pair;
    pair.kind = legato ? measure::StaffSlidePairKind::kLegatoSlide
                       : measure::StaffSlidePairKind::kShiftSlide;
    pair.from_head = from_head;
    pair.to_head = to_head;
    return pair;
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
                                   std::vector<measure::ConnectorMark> connectors,
                                   std::vector<measure::StaffSlidePair> slides) {
    measure::StaffSymbols symbols;
    symbols.index = index;
    symbols.noteheads = std::move(noteheads);
    symbols.stems = std::move(stems);
    symbols.connectors = std::move(connectors);
    symbols.slide_pairs = std::move(slides);
    return symbols;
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

skeleton::SkeletonResult make_skeleton(std::vector<skeleton::MeasureCrop> crops) {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.clef = skeleton::Clef::kBass;
    skeleton.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    skeleton.measures = std::move(crops);
    return skeleton;
}

const assemble::Note* find_note(const assemble::Beat& beat, int string) {
    for (const assemble::Note& note : beat.notes) {
        if (note.string == string) {
            return &note;
        }
    }
    return nullptr;
}

bool has_slide(const assemble::Note& note, assemble::SlideKind kind) {
    for (const assemble::SlideKind slide : note.slides) {
        if (slide == kind) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("writers rhythm: pair slide 只写起点（legatoSlideTo/shiftSlideTo），不写 slur/hammer",
          "[writers][rhythm][slide]") {
    SECTION("legato pair slide 只写起点 legatoSlideTo，不写 slur/hammer") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        // 起点 head0 线4=31（TAB s1 f3）；目标 head1 线3=35（TAB s1 f7）。
        measure::StaffSymbols symbols =
            make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 3)},
                         {make_stem_of({0}), make_stem_of({1})}, {}, {pair_slide(0, 1, true)});
        measure::MeasureResult measures;
        measures.cells = {make_cell(
            1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(1, 7)})})};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const auto& out = layout.value().document.measures;
        REQUIRE(out.size() == 1);
        REQUIRE(out[0].beats.size() == 2);
        const assemble::Note* origin = find_note(out[0].beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(has_slide(*origin, assemble::SlideKind::kLegatoSlideTo));
        CHECK(origin->slides.size() == 1);
        CHECK(out[0].slurs.empty()); // pair slide 不产出 slur span（写层也不标 hammer 位）
        const assemble::Note* dest = find_note(out[0].beats[1], 1);
        REQUIRE(dest != nullptr);
        CHECK(dest->slides.empty()); // destination 不加 in/out 位
        CHECK_FALSE(has_lossy_code(layout.value(), "slide_dropped"));
    }
    SECTION("shift pair slide 只写起点 shiftSlideTo") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        measure::StaffSymbols symbols =
            make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 3)},
                         {make_stem_of({0}), make_stem_of({1})}, {}, {pair_slide(0, 1, false)});
        measure::MeasureResult measures;
        measures.cells = {make_cell(
            1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(1, 7)})})};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const auto& beats = layout.value().document.measures[0].beats;
        REQUIRE(beats.size() == 2);
        const assemble::Note* origin = find_note(beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(has_slide(*origin, assemble::SlideKind::kShiftSlideTo));
        CHECK(origin->slides.size() == 1);
        CHECK(layout.value().document.measures[0].slurs.empty());
        CHECK_FALSE(has_lossy_code(layout.value(), "slide_dropped"));
    }
}

TEST_CASE("writers rhythm: 单侧 in/out slide 保持原路径（不经 pair 起点）",
          "[writers][rhythm][slide]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    measure::StaffSymbols symbols =
        make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 3)},
                     {make_stem_of({0}), make_stem_of({1})}, {}, {});
    measure::TabNote first = tab_note(1, 3);
    first.slide_out = measure::SlideKind::kOutUpwards;
    measure::TabNote second = tab_note(1, 7);
    second.slide_in = measure::SlideKind::kIntoFromBelow;
    measure::MeasureResult measures;
    measures.cells = {make_cell(1, {tab_column(0.10f, {first}), tab_column(0.60f, {second})})};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
    REQUIRE(layout.ok());
    const auto& beats = layout.value().document.measures[0].beats;
    const assemble::Note* a = find_note(beats[0], 1);
    const assemble::Note* b = find_note(beats[1], 1);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    CHECK(has_slide(*a, assemble::SlideKind::kOutUpwards));
    CHECK(has_slide(*b, assemble::SlideKind::kIntoFromBelow));
    CHECK(a->slides.size() == 1);
    CHECK(b->slides.size() == 1);
}

TEST_CASE("writers rhythm: pair slide 目标校验失败 → drop + slide_dropped lossy",
          "[writers][rhythm][slide]") {
    SECTION("目标拍没有同弦 TAB 音（错弦）") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        measure::StaffSymbols symbols =
            make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 3)},
                         {make_stem_of({0}), make_stem_of({1})}, {}, {pair_slide(0, 1, true)});
        measure::MeasureResult measures;
        measures.cells = {make_cell(
            1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(2, 2)})})};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const assemble::Note* origin = find_note(layout.value().document.measures[0].beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(origin->slides.empty());
        CHECK(has_lossy_code(layout.value(), "slide_dropped"));
    }

    SECTION("目标音高与目标 head 不一致（错品）") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        measure::StaffSymbols symbols =
            make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 3)},
                         {make_stem_of({0}), make_stem_of({1})}, {}, {pair_slide(0, 1, true)});
        measure::MeasureResult measures;
        // 目标 head 音高 35，但 TAB 写 s1 f5=33 → 错品。
        measures.cells = {make_cell(
            1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(1, 5)})})};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const assemble::Note* origin = find_note(layout.value().document.measures[0].beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(origin->slides.empty());
        CHECK(has_lossy_code(layout.value(), "slide_dropped"));
    }

    SECTION("目标在同一个事件（和弦内 pair）") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        measure::StaffSymbols symbols =
            make_symbols(1, {head_on_line(40.0f, 4), head_in_space(40.0f, 3)},
                         {make_stem_of({0, 1})}, {}, {pair_slide(0, 1, true)});
        measure::MeasureResult measures;
        measures.cells = {make_cell(1, {tab_column(0.10f, {tab_note(1, 3), tab_note(2, 0)})})};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const assemble::Note* origin = find_note(layout.value().document.measures[0].beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(origin->slides.empty());
        CHECK(has_lossy_code(layout.value(), "slide_dropped"));
    }

    SECTION("中间夹休止") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        measure::StaffSymbols symbols = make_symbols(
            1, {head_on_line(40.0f, 4), head_on_line(140.0f, 4), head_on_line(240.0f, 3)},
            {make_stem_of({0}), make_stem_of({1}), make_stem_of({2})}, {},
            {pair_slide(0, 2, true)});
        measure::MeasureCell cell = make_cell(
            1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.60f, {tab_note(1, 7)})});
        measure::RestData rests;
        rests.index = 1;
        measure::StaffRest rest;
        rest.kind = measure::RestKind::kQuarter;
        rest.box = common::Rect{130, 90, 20, 10}; // 页面 x=140
        rests.rests.push_back(rest);
        cell.rests = std::move(rests);
        measure::MeasureResult measures;
        measures.cells = {std::move(cell)};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const assemble::Note* origin = find_note(layout.value().document.measures[0].beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(origin->slides.empty());
        CHECK(has_lossy_code(layout.value(), "slide_dropped"));
    }

    SECTION("目标不是下一同弦事件（中间有同弦音）") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        measure::StaffSymbols symbols = make_symbols(
            1, {head_on_line(40.0f, 4), head_on_line(140.0f, 3), head_on_line(240.0f, 3)},
            {make_stem_of({0}), make_stem_of({1}), make_stem_of({2})}, {},
            {pair_slide(0, 2, true)});
        measure::MeasureResult measures;
        measures.cells = {
            make_cell(1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.35f, {tab_note(1, 7)}),
                          tab_column(0.60f, {tab_note(1, 7)})})};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const assemble::Note* origin = find_note(layout.value().document.measures[0].beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(origin->slides.empty());
        CHECK(has_lossy_code(layout.value(), "slide_dropped"));
    }
}

TEST_CASE("writers rhythm: 和弦里只给起点那个音加 pair slide", "[writers][rhythm][slide]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    // 拍0：s1 f3(31)=head0 线4，s2 f5(38)=head1 线2；拍1：s1 f7(35)=head2 线3，s2 f5(38)=head3
    // 线2。
    measure::StaffSymbols symbols =
        make_symbols(1,
                     {head_on_line(40.0f, 4), head_on_line(40.0f, 2), head_on_line(240.0f, 3),
                      head_on_line(240.0f, 2)},
                     {make_stem_of({0, 1}), make_stem_of({2, 3})}, {}, {pair_slide(0, 2, true)});
    measure::MeasureResult measures;
    measures.cells = {make_cell(1, {tab_column(0.10f, {tab_note(1, 3), tab_note(2, 5)}),
                                    tab_column(0.60f, {tab_note(1, 7), tab_note(2, 5)})})};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
    REQUIRE(layout.ok());
    const auto& beats = layout.value().document.measures[0].beats;
    const assemble::Note* origin_low = find_note(beats[0], 1);
    const assemble::Note* origin_high = find_note(beats[0], 2);
    REQUIRE(origin_low != nullptr);
    REQUIRE(origin_high != nullptr);
    CHECK(has_slide(*origin_low, assemble::SlideKind::kLegatoSlideTo));
    CHECK(layout.value().document.measures[0].slurs.empty());
    CHECK(origin_high->slides.empty());
    CHECK_FALSE(has_lossy_code(layout.value(), "slide_dropped"));
}

TEST_CASE("writers rhythm: 和弦同音高多弦的起点映射歧义 → drop", "[writers][rhythm][slide]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    measure::StaffSymbols symbols =
        make_symbols(1, {head_in_space(40.0f, 3), head_on_line(240.0f, 3)},
                     {make_stem_of({0}), make_stem_of({1})}, {}, {pair_slide(0, 1, true)});
    measure::MeasureResult measures;
    // s1 f5=33 与 s2 f0=33 同音高：head0 无法唯一映射到某个 TAB 音。
    measures.cells = {make_cell(1, {tab_column(0.10f, {tab_note(1, 5), tab_note(2, 0)}),
                                    tab_column(0.60f, {tab_note(1, 7)})})};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
    REQUIRE(layout.ok());
    const assemble::Note* origin = find_note(layout.value().document.measures[0].beats[0], 1);
    REQUIRE(origin != nullptr);
    CHECK(origin->slides.empty());
    CHECK(has_lossy_code(layout.value(), "slide_dropped"));
}

TEST_CASE("writers rhythm: tie 优先于 pair slide（清 slides 并记 slide_dropped）",
          "[writers][rhythm][slide][tie]") {
    skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
    // 拍0→拍1 tie（同弦同品 3）；拍1 又有指向拍2 的 legato pair → tie 优先，不写 slide。
    measure::StaffSymbols symbols =
        make_symbols(1, {head_on_line(40.0f, 4), head_on_line(140.0f, 4), head_on_line(240.0f, 3)},
                     {make_stem_of({0}), make_stem_of({1}), make_stem_of({2})}, {tie_arc(0, 1)},
                     {pair_slide(1, 2, true)});
    measure::TabNote tied_note = tab_note(1, 3, true);
    tied_note.slide_out = measure::SlideKind::kOutUpwards;
    measure::MeasureResult measures;
    measures.cells = {
        make_cell(1, {tab_column(0.10f, {tab_note(1, 3)}), tab_column(0.35f, {tied_note}),
                      tab_column(0.60f, {tab_note(1, 7)})})};

    const auto layout = assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
    REQUIRE(layout.ok());
    const auto& beats = layout.value().document.measures[0].beats;
    REQUIRE(beats.size() == 3);
    const assemble::Note* tied = find_note(beats[1], 1);
    REQUIRE(tied != nullptr);
    CHECK(tied->kind == assemble::NoteKind::kTie);
    CHECK(tied->slides.empty()); // tie 清空 slides（单侧 out 与 pair 都不写）
    CHECK(has_lossy_code(layout.value(), "slide_dropped"));
}

TEST_CASE("writers rhythm: 无 TAB 列时 staff 音高路径同样写 legato pair 并校验目标",
          "[writers][rhythm][slide]") {
    SECTION("同弦目标成立 → 写起点 legatoSlideTo") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        // head0 线4=31→s1 f3；head1 线4 加 ♯ → 32→s1 f4（同弦）。无 TAB 列。
        measure::StaffSymbols symbols =
            make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 4)},
                         {make_stem_of({0}), make_stem_of({1})}, {}, {pair_slide(0, 1, true)});
        measure::Accidental sharp;
        sharp.kind = measure::AccidentalKind::kSharp;
        sharp.notehead_index = 1;
        sharp.box = common::Rect{226, 78, 8, 16};
        symbols.accidentals.push_back(sharp);
        measure::MeasureResult measures;
        measures.cells = {make_cell(1, {})};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const auto& beats = layout.value().document.measures[0].beats;
        REQUIRE(beats.size() == 2);
        const assemble::Note* origin = find_note(beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(origin->fret == 3);
        CHECK(has_slide(*origin, assemble::SlideKind::kLegatoSlideTo));
        CHECK(layout.value().document.measures[0].slurs.empty());
        const assemble::Note* dest = find_note(beats[1], 1);
        REQUIRE(dest != nullptr);
        CHECK(dest->fret == 4);
        CHECK(dest->slides.empty());
        CHECK_FALSE(has_lossy_code(layout.value(), "slide_dropped"));
    }

    SECTION("目标落在别的弦 → drop") {
        skeleton::SkeletonResult skeleton = make_skeleton({make_crop(1)});
        // head1 线3=35 在标准调弦下 locate_fret→s2 f2，与起点 s1 不同弦。
        measure::StaffSymbols symbols =
            make_symbols(1, {head_on_line(40.0f, 4), head_on_line(240.0f, 3)},
                         {make_stem_of({0}), make_stem_of({1})}, {}, {pair_slide(0, 1, true)});
        measure::MeasureResult measures;
        measures.cells = {make_cell(1, {})};

        const auto layout =
            assemble::assemble_layout(skeleton, measures, make_metadata(), {symbols});
        REQUIRE(layout.ok());
        const assemble::Note* origin = find_note(layout.value().document.measures[0].beats[0], 1);
        REQUIRE(origin != nullptr);
        CHECK(origin->slides.empty());
        CHECK(has_lossy_code(layout.value(), "slide_dropped"));
    }
}
