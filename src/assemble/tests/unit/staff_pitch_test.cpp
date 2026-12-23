#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../layout/staff_pitch.hpp"

namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::assemble::detail;

namespace {

measure::NoteHead make_head(measure::NoteHeadPosition position, int line_index, int space_index) {
    measure::NoteHead head;
    head.position = position;
    head.line_index = line_index;
    head.space_index = space_index;
    return head;
}

measure::StaffSymbols make_symbols(std::vector<measure::NoteHead> heads) {
    measure::StaffSymbols symbols;
    symbols.noteheads = std::move(heads);
    return symbols;
}

detail::PitchContext make_context(skeleton::Clef clef, int fifths = 0) {
    detail::PitchContext context;
    context.clef = clef;
    context.key_fifths = fifths;
    context.tuning = {28, 33, 38, 43};
    context.fret_count = 24;
    context.clef_transpose = -12;
    return context;
}

} // namespace

TEST_CASE("staff pitch: 调号/还原号、加线外推与未知谱号", "[writers][staff_pitch]") {
    // 贝斯谱最下线写谱 G2，发声 G1。
    const auto g2 = detail::staff_head_pitch(
        0, make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 4, -1)}),
        make_context(skeleton::Clef::kBass));
    REQUIRE(g2.has_value());
    CHECK(*g2 == 31);

    // 第三线 F3：一个升号 → F#3；显式还原号覆盖调号 → F3。
    measure::StaffSymbols f3 = make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 1, -1)});
    const auto sharp = detail::staff_head_pitch(0, f3, make_context(skeleton::Clef::kBass, 1));
    REQUIRE(sharp.has_value());
    CHECK(*sharp == 42);
    measure::Accidental natural;
    natural.kind = measure::AccidentalKind::kNatural;
    natural.notehead_index = 0;
    f3.accidentals.push_back(natural);
    const auto flattened = detail::staff_head_pitch(0, f3, make_context(skeleton::Clef::kBass, 1));
    REQUIRE(flattened.has_value());
    CHECK(*flattened == 41);

    // 五线下第一条加线 E2；五线上第一条加线 C4。
    const auto below = detail::staff_head_pitch(
        0, make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 5, -1)}),
        make_context(skeleton::Clef::kBass));
    REQUIRE(below.has_value());
    CHECK(*below == 28);
    const auto above = detail::staff_head_pitch(
        0, make_symbols({make_head(measure::NoteHeadPosition::kOnLine, -1, -1)}),
        make_context(skeleton::Clef::kBass));
    REQUIRE(above.has_value());
    CHECK(*above == 48);

    // 未知谱号不猜音高。
    const auto unknown = detail::staff_head_pitch(
        0, make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 4, -1)}),
        make_context(skeleton::Clef::kUnknown));
    CHECK_FALSE(unknown.has_value());
}

TEST_CASE("staff pitch: locate_fret 取最低把位并拒绝无位置", "[writers][staff_pitch]") {
    const std::vector<int> tuning = {28, 33, 38, 43};
    const auto open_g = detail::locate_fret(43, tuning, 24);
    REQUIRE(open_g.has_value());
    CHECK(open_g->first == 4);
    CHECK(open_g->second == 0);
    // 45 = A2：四弦 2 品比三弦 7 品更近。
    const auto a2 = detail::locate_fret(45, tuning, 24);
    REQUIRE(a2.has_value());
    CHECK(a2->first == 4);
    CHECK(a2->second == 2);
    // 超出最低弦空弦且品位超上限 → 无位置。
    CHECK_FALSE(detail::locate_fret(20, tuning, 24).has_value());
    CHECK_FALSE(detail::locate_fret(34, tuning, 0).has_value());
}

TEST_CASE("staff pitch: 临时记号在小节内延续到同位置后续符头", "[writers][staff_pitch]") {
    // 同一谱面位置（A4 间）连续三个符头：第一个带 ♯，第二个沿用，第三个显式 ♮ 还原。
    measure::StaffSymbols symbols =
        make_symbols({make_head(measure::NoteHeadPosition::kInSpace, -1, -4),
                      make_head(measure::NoteHeadPosition::kInSpace, -1, -4),
                      make_head(measure::NoteHeadPosition::kInSpace, -1, -4)});
    measure::Accidental sharp;
    sharp.kind = measure::AccidentalKind::kSharp;
    sharp.notehead_index = 0;
    symbols.accidentals.push_back(sharp);
    measure::Accidental natural;
    natural.kind = measure::AccidentalKind::kNatural;
    natural.notehead_index = 2;
    symbols.accidentals.push_back(natural);
    const auto context = make_context(skeleton::Clef::kBass);
    const auto first = detail::staff_head_pitch(0, symbols, context);
    const auto carried = detail::staff_head_pitch(1, symbols, context);
    const auto restored = detail::staff_head_pitch(2, symbols, context);
    REQUIRE(first.has_value());
    REQUIRE(carried.has_value());
    REQUIRE(restored.has_value());
    CHECK(*first == 58);   // 写谱 A♯4 - 12
    CHECK(*carried == 58); // 同小节同位置沿用 ♯，原谱不再重画
    CHECK(*restored == 57);
}

TEST_CASE("staff pitch: 同拍和弦的弦分配互不重弦", "[writers][staff_pitch]") {
    const std::vector<int> tuning = {28, 33, 38, 43};
    // 45/48/60 各自按最低把位都会落到 4 弦（2/5/17 品）→ 同拍同弦；和弦分配必须错开。
    const auto chord = detail::locate_chord_frets({45, 48, 60}, tuning, 24, {});
    REQUIRE(chord.has_value());
    REQUIRE(chord->size() == 3);
    std::vector<int> strings;
    for (std::size_t index = 0; index < chord->size(); ++index) {
        const auto [string, fret] = (*chord)[index];
        strings.push_back(string);
        CHECK(tuning[static_cast<std::size_t>(string - 1)] + fret ==
              std::vector<int>{45, 48, 60}[index]);
        CHECK(fret >= 0);
        CHECK(fret <= 24);
    }
    std::sort(strings.begin(), strings.end());
    CHECK(strings == std::vector<int>{2, 3, 4});

    // 单音仍与 locate_fret 一致；tie 占用的弦不参与分配。
    const auto single = detail::locate_chord_frets({43}, tuning, 24, {});
    REQUIRE(single.has_value());
    CHECK(*single == std::vector<std::pair<int, int>>{{4, 0}});
    const auto blocked = detail::locate_chord_frets({43}, tuning, 24, {4});
    REQUIRE(blocked.has_value());
    CHECK(*blocked == std::vector<std::pair<int, int>>{{3, 5}});

    // 4 弦放不下 5 个音 / 音高超出所有弦 → 不猜。
    CHECK_FALSE(detail::locate_chord_frets({28, 33, 38, 43, 48}, tuning, 24, {}).has_value());
    CHECK_FALSE(detail::locate_chord_frets({20}, tuning, 24, {}).has_value());
}
