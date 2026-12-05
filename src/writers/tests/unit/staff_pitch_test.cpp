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

measure::NoteHead make_head(measure::NoteHeadPosition position, int line_index,
                            int space_index) {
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

TEST_CASE("staff pitch: 贝斯谱最下线 G2 → 发声音高 G1", "[writers][staff_pitch]") {
    const measure::StaffSymbols symbols =
        make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 4, -1)});
    const auto pitch = detail::staff_head_pitch(0, symbols, make_context(skeleton::Clef::kBass));
    REQUIRE(pitch.has_value());
    CHECK(*pitch == 31);
}

TEST_CASE("staff pitch: 线间与谱表外位置按 diatonic step 外推", "[writers][staff_pitch]") {
    // 贝斯谱最下间 A2 = 45 写谱，发声音高 33。
    const measure::StaffSymbols space_symbols =
        make_symbols({make_head(measure::NoteHeadPosition::kInSpace, -1, 3)});
    const auto space = detail::staff_head_pitch(0, space_symbols,
                                                make_context(skeleton::Clef::kBass));
    REQUIRE(space.has_value());
    CHECK(*space == 33);
    // 五线下方第一条加线 E2（line_index=5）：写谱 40，发声 28（空 E 弦）。
    const measure::StaffSymbols below_symbols =
        make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 5, -1)});
    const auto below = detail::staff_head_pitch(0, below_symbols,
                                                make_context(skeleton::Clef::kBass));
    REQUIRE(below.has_value());
    CHECK(*below == 28);
    // 五线上方第一条加线 C4（line_index=-1）：写谱 60，发声 48。
    const measure::StaffSymbols above_symbols =
        make_symbols({make_head(measure::NoteHeadPosition::kOnLine, -1, -1)});
    const auto above = detail::staff_head_pitch(0, above_symbols,
                                                make_context(skeleton::Clef::kBass));
    REQUIRE(above.has_value());
    CHECK(*above == 48);
}

TEST_CASE("staff pitch: 调号升 F 与显式降号覆盖调号", "[writers][staff_pitch]") {
    // 第三线 F3：调号 1 个升号 → F#3（写谱 54 / 发声 42）。
    const measure::StaffSymbols symbols =
        make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 1, -1)});
    const auto sharp = detail::staff_head_pitch(0, symbols,
                                                make_context(skeleton::Clef::kBass, 1));
    REQUIRE(sharp.has_value());
    CHECK(*sharp == 42);

    // 同一符头挂显式还原号 ♮ → F♮3（写谱 53 / 发声 41），调号的升号被覆盖。
    measure::StaffSymbols flat_symbols = symbols;
    measure::Accidental flat;
    flat.kind = measure::AccidentalKind::kNatural;
    flat.notehead_index = 0;
    flat_symbols.accidentals.push_back(flat);
    const auto flattened = detail::staff_head_pitch(0, flat_symbols,
                                                    make_context(skeleton::Clef::kBass, 1));
    REQUIRE(flattened.has_value());
    CHECK(*flattened == 41);
}

TEST_CASE("staff pitch: 高音谱号最下线 E4 换算正确", "[writers][staff_pitch]") {
    const measure::StaffSymbols symbols =
        make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 4, -1)});
    const auto pitch = detail::staff_head_pitch(0, symbols, make_context(skeleton::Clef::kTreble));
    REQUIRE(pitch.has_value());
    CHECK(*pitch == 52); // E4 写谱 64，移调 -12 → 52
}

TEST_CASE("staff pitch: 谱号未知时不猜音高", "[writers][staff_pitch]") {
    const measure::StaffSymbols symbols =
        make_symbols({make_head(measure::NoteHeadPosition::kOnLine, 4, -1)});
    CHECK_FALSE(detail::staff_head_pitch(0, symbols, make_context(skeleton::Clef::kUnknown))
                    .has_value());
}

TEST_CASE("staff pitch: 音高到弦品取最低把位", "[writers][staff_pitch]") {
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
