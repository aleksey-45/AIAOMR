#include <optional>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../score_doc/staff_pitch.hpp"

namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::writers::detail;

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
