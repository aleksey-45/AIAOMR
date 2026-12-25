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

// staff-only 写谱口径：tuning 空、clef_transpose=0 → staff_head_pitch 返回写谱 MIDI。
detail::PitchContext make_written_context(skeleton::Clef clef, int fifths = 0) {
    detail::PitchContext context;
    context.clef = clef;
    context.key_fifths = fifths;
    context.clef_transpose = 0;
    return context;
}

measure::NoteHead timed_head(measure::NoteHeadPosition position, int line_index, int space_index,
                             float cx, float cy = 0.0f) {
    measure::NoteHead head = make_head(position, line_index, space_index);
    head.cx = cx;
    head.cy = cy;
    return head;
}

void attach_accidental(measure::StaffSymbols& symbols, int head_index,
                       measure::AccidentalKind kind) {
    measure::Accidental accidental;
    accidental.kind = kind;
    accidental.notehead_index = head_index;
    symbols.accidentals.push_back(accidental);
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

TEST_CASE("staff pitch: 临时号按时间序延续/♮取消/再♯覆盖/小节线回 key",
          "[writers][staff_pitch][accidental]") {
    SECTION("同位置（同 cx）临时记号延续到后续符头") {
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
    const auto context = make_written_context(skeleton::Clef::kBass, 0);
    const auto a4 = [](float cx) {
        return timed_head(measure::NoteHeadPosition::kInSpace, -1, -4, cx);
    };
    // 数组下标顺序故意打乱；时间序按 cx：50(自然) → 100(♯) → 150(♮) → 200/250(自然)
    // → 300(♯) → 350(♯)。A4=69，A♯4=70。
    measure::StaffSymbols symbols =
        make_symbols({a4(100), a4(50), a4(200), a4(150), a4(250), a4(300), a4(350)});
    attach_accidental(symbols, 0, measure::AccidentalKind::kSharp);
    attach_accidental(symbols, 3, measure::AccidentalKind::kNatural);
    attach_accidental(symbols, 5, measure::AccidentalKind::kSharp);
    const std::vector<int> expected = {70, 69, 69, 69, 69, 70, 70};
    for (std::size_t index = 0; index < expected.size(); ++index) {
        const auto pitch = detail::staff_head_pitch(static_cast<int>(index), symbols, context);
        REQUIRE(pitch.has_value());
        CHECK(*pitch == expected[index]);
    }

    // key +5（B 大调：A 本应为 A♯）：m1 显式♮取消后后续仍 0；m2 新符号回 key=A♯。
    const auto key_context = make_written_context(skeleton::Clef::kBass, 5);
    measure::StaffSymbols measure1 = make_symbols({a4(0), a4(10), a4(20)});
    attach_accidental(measure1, 1, measure::AccidentalKind::kNatural);
    const auto first = detail::staff_head_pitch(0, measure1, key_context);
    const auto cancelled = detail::staff_head_pitch(1, measure1, key_context);
    const auto carried_natural = detail::staff_head_pitch(2, measure1, key_context);
    REQUIRE(first.has_value());
    REQUIRE(cancelled.has_value());
    REQUIRE(carried_natural.has_value());
    CHECK(*first == 70);           // key A♯
    CHECK(*cancelled == 69);       // 显式♮
    CHECK(*carried_natural == 69); // 后续沿用 ♮
    measure::StaffSymbols measure2 = make_symbols({a4(0)});
    const auto reset = detail::staff_head_pitch(0, measure2, key_context);
    REQUIRE(reset.has_value());
    CHECK(*reset == 70); // 小节线清空临时号，回 key A♯
}

TEST_CASE("staff pitch: 临时号只对同 staff 同 letter+octave 延续（异 octave/线间/和弦）",
          "[writers][staff_pitch][accidental]") {
    const auto context = make_written_context(skeleton::Clef::kBass, 0);
    const auto g2 = [](float cx, float cy = 0.0f) {
        return timed_head(measure::NoteHeadPosition::kOnLine, 4, -1, cx, cy);
    };
    const auto f3 = [](float cx, float cy = 0.0f) {
        return timed_head(measure::NoteHeadPosition::kOnLine, 1, -1, cx, cy);
    };
    // 同拍和弦（cx=100）：F3 在上（cy=0）先处理，G2 在下（cy=20）带♭。各按线位：
    // F3 不受 G♭ 影响；随后 x=200 的 G2 沿用♭；x=300 的 F3 仍自然。
    measure::StaffSymbols chord = make_symbols({g2(100, 20), f3(100, 0), g2(200), f3(300)});
    attach_accidental(chord, 0, measure::AccidentalKind::kFlat);
    const std::vector<int> expected = {42, 53, 42, 53};
    for (std::size_t index = 0; index < expected.size(); ++index) {
        const auto pitch = detail::staff_head_pitch(static_cast<int>(index), chord, context);
        REQUIRE(pitch.has_value());
        CHECK(*pitch == expected[index]);
    }
    // 异八度：B2 带♯ 不传播到 B3（同 letter 不同 octave），B2 后续仍♯。B2=47→48，B3=59。
    const auto b2 = [](float cx) {
        return timed_head(measure::NoteHeadPosition::kOnLine, 3, -1, cx);
    };
    const auto b3 = [](float cx) {
        return timed_head(measure::NoteHeadPosition::kInSpace, -1, -1, cx);
    };
    measure::StaffSymbols octave = make_symbols({b2(100), b3(200), b2(300)});
    attach_accidental(octave, 0, measure::AccidentalKind::kSharp);
    const auto low_sharp = detail::staff_head_pitch(0, octave, context);
    const auto high = detail::staff_head_pitch(1, octave, context);
    const auto low_carried = detail::staff_head_pitch(2, octave, context);
    REQUIRE(low_sharp.has_value());
    REQUIRE(high.has_value());
    REQUIRE(low_carried.has_value());
    CHECK(*low_sharp == 48);
    CHECK(*high == 59);
    CHECK(*low_carried == 48);
    // 异 staff：另一行同线位 G2 没有自己的♭/♯ 状态 → 回 key 自然 G2=43。
    measure::StaffSymbols other_staff = make_symbols({g2(100)});
    const auto independent = detail::staff_head_pitch(0, other_staff, context);
    REQUIRE(independent.has_value());
    CHECK(*independent == 43);
}

TEST_CASE("staff pitch: treble 基音 E4 下临时号同位置延续与小节线回 key",
          "[writers][staff_pitch][accidental][treble]") {
    const auto context = make_written_context(skeleton::Clef::kTreble, 0);
    const auto g4 = [](float cx) {
        return timed_head(measure::NoteHeadPosition::kOnLine, 3, -1, cx);
    };
    const auto f5 = [](float cx) {
        return timed_head(measure::NoteHeadPosition::kOnLine, 0, -1, cx);
    };
    const auto e4 = [](float cx) {
        return timed_head(measure::NoteHeadPosition::kOnLine, 4, -1, cx);
    };
    measure::StaffSymbols symbols = make_symbols({g4(100), g4(200), f5(250), g4(300), e4(400)});
    attach_accidental(symbols, 0, measure::AccidentalKind::kSharp);
    const std::vector<int> expected = {68, 68, 77, 68, 64};
    for (std::size_t index = 0; index < expected.size(); ++index) {
        const auto pitch = detail::staff_head_pitch(static_cast<int>(index), symbols, context);
        REQUIRE(pitch.has_value());
        CHECK(*pitch == expected[index]);
    }
    measure::StaffSymbols next_measure = make_symbols({g4(100)});
    const auto reset = detail::staff_head_pitch(0, next_measure, context);
    REQUIRE(reset.has_value());
    CHECK(*reset == 67); // 小节线清空 ♯，回 key 自然 G4
    // key +1（F♯）：F5 读作 F♯5=78；G4 不受影响。
    const auto sharp_key = make_written_context(skeleton::Clef::kTreble, 1);
    const auto f = detail::staff_head_pitch(0, make_symbols({f5(100)}), sharp_key);
    const auto g = detail::staff_head_pitch(0, make_symbols({g4(100)}), sharp_key);
    REQUIRE(f.has_value());
    REQUIRE(g.has_value());
    CHECK(*f == 78);
    CHECK(*g == 67);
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
