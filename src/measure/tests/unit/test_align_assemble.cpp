// M3d：TAB×staff 对齐 + 逐拍装配 + read_measure 端到端（合成裁片）。
// 覆盖计划 §4.3/§4.4：一对一/和弦/装饰块/冲突，4/4 常见节奏/附点/休止/tie/自洽/重复弦/品位越界。
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../../align.hpp"
#include "../../assemble.hpp"
#include "../../rhythm.hpp"
#include "../../tab_digits.hpp"
#include "../staff_synthetic.hpp"
#include "../synthetic_page.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;

namespace {

constexpr int kTicksPerBeat = 480;
constexpr int kBarTicks = 1920;   // 4/4
constexpr float kDeg = 18.0f;

measure::RhythmEvent make_event(int x, int tick, int duration, bool rest = false) {
    measure::RhythmEvent event;
    event.x_center = x;
    event.onset_tick = tick;
    event.duration_ticks = duration;
    event.rest = rest;
    return event;
}

detail::TabBlock make_block(int x, int string, int fret, bool tied = false) {
    detail::TabBlock block;
    block.box = common::Rect{x - 5, 110, 10, 14};
    block.readable = true;
    block.string = string;
    block.value = fret;
    block.tied = tied;
    block.confidence = 0.9;
    return block;
}

detail::AlignResult align(const std::vector<measure::RhythmEvent>& events,
                          const std::vector<detail::TabBlock>& blocks) {
    return detail::align_onsets(events, blocks, kDeg, measure::MeasureThresholds{});
}

measure::MeasureContext context() {
    measure::MeasureContext value;
    value.strings = 4;
    value.ticks_per_beat = kTicksPerBeat;
    value.beats_per_measure = 4;
    return value;
}

detail::AssembleResult assemble(const std::vector<detail::AlignedOnset>& onsets,
                                const measure::MeasureThresholds& thresholds = {}) {
    return detail::assemble_measure(onsets, {}, context(), thresholds);
}

int total_ticks(const std::vector<measure::Beat>& beats) {
    int total = 0;
    for (const measure::Beat& beat : beats) {
        total += beat.duration_ticks;
    }
    return total;
}

}  // namespace

TEST_CASE("align: 一对一 + 一个 onset 挂多块（和弦）", "[measure][align]") {
    const std::vector<measure::RhythmEvent> events = {make_event(100, 0, kTicksPerBeat),
                                                      make_event(300, kTicksPerBeat, kTicksPerBeat)};
    const std::vector<detail::TabBlock> blocks = {make_block(100, 1, 3), make_block(300, 2, 5),
                                                  make_block(301, 1, 7)};
    const detail::AlignResult result = align(events, blocks);
    CHECK(result.conflict.empty());
    REQUIRE(result.onsets.size() == 2);
    CHECK(result.onsets[0].blocks.size() == 1);
    CHECK(result.onsets[1].blocks.size() == 2);
    CHECK(result.evidence.empty());
}

TEST_CASE("align: 未对齐的可读块只进 evidence（装饰记号）", "[measure][align]") {
    const std::vector<measure::RhythmEvent> events = {make_event(100, 0, kTicksPerBeat)};
    const std::vector<detail::TabBlock> blocks = {make_block(100, 1, 3), make_block(420, 2, 5)};
    const detail::AlignResult result = align(events, blocks);
    CHECK(result.conflict.empty());
    REQUIRE(result.onsets.size() == 1);
    CHECK(result.onsets[0].blocks.size() == 1);
    REQUIRE(result.evidence.size() == 1);
    CHECK(result.evidence.front().kind == "tab_digit");
    CHECK(result.evidence.front().label.find("orphan") != std::string::npos);
}

TEST_CASE("align: 判不准全部 abstain align_conflict", "[measure][align]") {
    SECTION("音符事件没有块") {
        const std::vector<measure::RhythmEvent> events = {make_event(100, 0, kTicksPerBeat),
                                                           make_event(300, kTicksPerBeat, kTicksPerBeat)};
        const std::vector<detail::TabBlock> blocks = {make_block(100, 1, 3)};
        const detail::AlignResult result = align(events, blocks);
        CHECK(result.conflict.find("no tab block") != std::string::npos);
    }
    SECTION("一个块有多个候选") {
        const std::vector<measure::RhythmEvent> events = {make_event(100, 0, kTicksPerBeat),
                                                           make_event(110, kTicksPerBeat, kTicksPerBeat)};
        const std::vector<detail::TabBlock> blocks = {make_block(105, 1, 3)};
        const detail::AlignResult result = align(events, blocks);
        CHECK(result.conflict.find("matches 2 events") != std::string::npos);
    }
    SECTION("块落到休止事件") {
        const std::vector<measure::RhythmEvent> events = {make_event(100, 0, kTicksPerBeat, true)};
        const std::vector<detail::TabBlock> blocks = {make_block(100, 1, 3)};
        const detail::AlignResult result = align(events, blocks);
        CHECK(result.conflict.find("rest event") != std::string::npos);
    }
    SECTION("块不可读") {
        const std::vector<measure::RhythmEvent> events = {make_event(100, 0, kTicksPerBeat)};
        std::vector<detail::TabBlock> blocks = {make_block(100, 1, 3)};
        blocks.front().readable = false;
        blocks.front().value = -1;
        const detail::AlignResult result = align(events, blocks);
        CHECK(result.conflict.find("unreadable") != std::string::npos);
    }
}

TEST_CASE("align: 连音延续（staff tie 弧）允许无 TAB 块", "[measure][align]") {
    measure::RhythmEvent first = make_event(100, 0, kTicksPerBeat);
    measure::RhythmEvent second = make_event(200, kTicksPerBeat, kTicksPerBeat);
    first.tie_out = true;
    second.tie_in = true;
    const std::vector<measure::RhythmEvent> events = {first, second};
    const std::vector<detail::TabBlock> blocks = {make_block(100, 1, 5)};
    const detail::AlignResult result = align(events, blocks);
    CHECK(result.conflict.empty());
    REQUIRE(result.onsets.size() == 2);
    CHECK(result.onsets[0].blocks.size() == 1);
    CHECK(result.onsets[1].blocks.empty());
}

TEST_CASE("assemble: 连音延续沿用前一个音的音高/弦号并成对 tie", "[measure][assemble]") {
    std::vector<measure::RhythmEvent> events = {make_event(80, 0, kTicksPerBeat),
                                                make_event(160, kTicksPerBeat, kTicksPerBeat),
                                                make_event(240, 960, kTicksPerBeat, true),
                                                make_event(320, 1440, kTicksPerBeat, true)};
    events[0].tie_out = true;
    events[1].tie_in = true;
    std::vector<detail::TabBlock> blocks = {make_block(80, 2, 5)};
    const std::vector<detail::AlignedOnset> onsets = {{&events[0], {&blocks[0]}},
                                                      {&events[1], {}},
                                                      {&events[2], {}},
                                                      {&events[3], {}}};
    const detail::AssembleResult result = assemble(onsets);
    CHECK(result.abstain.empty());
    REQUIRE(result.beats.size() == 4);
    REQUIRE(result.beats[0].notes.size() == 1);
    CHECK(result.beats[0].notes[0].tie_out);
    REQUIRE(result.beats[1].notes.size() == 1);
    CHECK(result.beats[1].notes[0].string == 2);
    CHECK(result.beats[1].notes[0].fret == 5);
    CHECK(result.beats[1].notes[0].tie_in);
    CHECK_FALSE(result.beats[1].notes[0].tie_out);
    CHECK(result.beats[1].tick == kTicksPerBeat);
}

TEST_CASE("assemble: 4/4 常见节奏 + 和弦 + 休止", "[measure][assemble]") {
    std::vector<measure::RhythmEvent> events = {
        make_event(80, 0, kTicksPerBeat),            // 四分
        make_event(200, kTicksPerBeat, 240),         // 八分（和弦两弦）
        make_event(280, 720, 240, true),             // 八分休止
        make_event(400, 960, 960),                   // 二分
    };
    std::vector<detail::TabBlock> blocks = {make_block(80, 1, 3), make_block(200, 2, 5),
                                            make_block(200, 1, 7), make_block(400, 3, 2)};
    const std::vector<detail::AlignedOnset> onsets = {{&events[0], {&blocks[0]}},
                                                      {&events[1], {&blocks[1], &blocks[2]}},
                                                      {&events[2], {}},
                                                      {&events[3], {&blocks[3]}}};
    const detail::AssembleResult result =
        detail::assemble_measure(onsets, {measure::Evidence{"head", {10, 30, 5, 5}, 0.9, ""}},
                                 context(), measure::MeasureThresholds{});
    CHECK(result.abstain.empty());
    REQUIRE(result.beats.size() == 4);
    CHECK(total_ticks(result.beats) == kBarTicks);
    // 拍/音的 tick 与 rhythm 的 onset 一致。
    CHECK(result.beats[0].tick == 0);
    CHECK(result.beats[0].notes.size() == 1);
    CHECK(result.beats[0].notes[0].string == 1);
    CHECK(result.beats[0].notes[0].fret == 3);
    CHECK(result.beats[0].notes[0].duration_ticks == kTicksPerBeat);
    // 和弦：同 onset 多 Note，按弦号升序（1=最低音弦）。
    REQUIRE(result.beats[1].notes.size() == 2);
    CHECK(result.beats[1].notes[0].string == 1);
    CHECK(result.beats[1].notes[0].fret == 7);
    CHECK(result.beats[1].notes[1].string == 2);
    CHECK(result.beats[1].notes[1].fret == 5);
    CHECK(result.beats[1].tick == kTicksPerBeat);
    // 休止拍没有音。
    CHECK(result.beats[2].rest);
    CHECK(result.beats[2].notes.empty());
    CHECK(result.beats[2].duration_ticks == 240);
    CHECK(result.beats[3].tick == 960);
    CHECK(result.beats[3].duration_ticks == 960);
    // rhythm 证据带可画 label（dump/review 直接画，不重扫）。
    REQUIRE(result.evidence.size() == 1);
    CHECK(result.evidence.front().label == "head 10");
}

TEST_CASE("assemble: 附点/休止时值原样透传", "[measure][assemble]") {
    std::vector<measure::RhythmEvent> events = {make_event(80, 0, 720),   // 附点四分
                                                make_event(200, 720, 240),
                                                make_event(300, 960, 960, true)};
    std::vector<detail::TabBlock> blocks = {make_block(80, 1, 3), make_block(200, 1, 5)};
    const std::vector<detail::AlignedOnset> onsets = {
        {&events[0], {&blocks[0]}}, {&events[1], {&blocks[1]}}, {&events[2], {}}};
    const detail::AssembleResult result = assemble(onsets);
    CHECK(result.abstain.empty());
    REQUIRE(result.beats.size() == 3);
    CHECK(result.beats[0].duration_ticks == 720);
    CHECK(result.beats[1].duration_ticks == 240);
    CHECK(result.beats[2].rest);
    CHECK(total_ticks(result.beats) == kBarTicks);
}

TEST_CASE("assemble: tied 块 -> tie_in，并回填同弦同品前一个音的 tie_out", "[measure][assemble]") {
    std::vector<measure::RhythmEvent> events = {make_event(80, 0, kTicksPerBeat),
                                                make_event(200, kTicksPerBeat, kTicksPerBeat),
                                                make_event(300, 960, kTicksPerBeat, true),
                                                make_event(380, 1440, kTicksPerBeat, true)};
    std::vector<detail::TabBlock> blocks = {make_block(80, 1, 3),
                                            make_block(200, 1, 3, /*tied=*/true)};
    const std::vector<detail::AlignedOnset> onsets = {{&events[0], {&blocks[0]}},
                                                      {&events[1], {&blocks[1]}},
                                                      {&events[2], {}},
                                                      {&events[3], {}}};
    const detail::AssembleResult result = assemble(onsets);
    CHECK(result.abstain.empty());
    REQUIRE(result.beats.size() == 4);
    CHECK_FALSE(result.beats[0].notes[0].tie_in);
    CHECK(result.beats[0].notes[0].tie_out);
    CHECK(result.beats[1].notes[0].tie_in);
    CHECK_FALSE(result.beats[1].notes[0].tie_out);
}

TEST_CASE("assemble: 小节时值不自洽/重复弦/品位越界 -> abstain", "[measure][assemble]") {
    SECTION("bar_duration_mismatch") {
        std::vector<measure::RhythmEvent> events = {make_event(80, 0, kTicksPerBeat)};
        std::vector<detail::TabBlock> blocks = {make_block(80, 1, 3)};
        const detail::AssembleResult result = assemble({{&events[0], {&blocks[0]}}});
        CHECK(result.abstain == "bar_duration_mismatch");
        CHECK(result.beats.empty());
        CHECK(result.detail.find("sum=480") != std::string::npos);
    }
    SECTION("duplicate_string") {
        std::vector<measure::RhythmEvent> events = {make_event(80, 0, kTicksPerBeat),
                                                    make_event(200, kTicksPerBeat, kTicksPerBeat),
                                                    make_event(300, 960, kTicksPerBeat),
                                                    make_event(400, 1440, kTicksPerBeat)};
        std::vector<detail::TabBlock> blocks = {make_block(80, 1, 3), make_block(81, 1, 5),
                                                make_block(200, 1, 5), make_block(300, 2, 2),
                                                make_block(400, 2, 4)};
        std::vector<detail::AlignedOnset> onsets = {{&events[0], {&blocks[0], &blocks[1]}},
                                                    {&events[1], {&blocks[2]}},
                                                    {&events[2], {&blocks[3]}},
                                                    {&events[3], {&blocks[4]}}};
        const detail::AssembleResult result = assemble(onsets);
        CHECK(result.abstain == "duplicate_string");
    }
    SECTION("fret_out_of_range") {
        std::vector<measure::RhythmEvent> events = {make_event(80, 0, kBarTicks)};
        std::vector<detail::TabBlock> blocks = {make_block(80, 1, 25)};
        const detail::AssembleResult result = assemble({{&events[0], {&blocks[0]}}});
        CHECK(result.abstain == "fret_out_of_range");
        CHECK(result.detail.find("fret=25") != std::string::npos);
    }
}

TEST_CASE("read_measure 端到端: 五线节奏 + 符头/符干/beam + TAB 数字 -> 真 beats",
          "[measure][read_measure]") {
    test::CropSpec spec;
    spec.width = 560;
    spec.frets = {{1, 80, 3}, {1, 160, 4}, {2, 300, 5}, {1, 440, 2}};
    skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    // 两个八分（共享横梁）+ 一个四分 + 一个二分（空心符头）。
    test::draw_filled_head(crop.image, spec, 80, 21);
    test::draw_filled_head(crop.image, spec, 160, 21);
    const int left_stem = test::draw_stem(crop.image, spec, 80, 21, false);
    const int right_stem = test::draw_stem(crop.image, spec, 160, 21, false);
    test::draw_beam(crop.image, spec, left_stem, 79, right_stem, 79);
    test::draw_filled_head(crop.image, spec, 300, 21);
    test::draw_stem(crop.image, spec, 300, 21, false);
    test::draw_hollow_head(crop.image, spec, 440, 21, false);
    test::draw_stem(crop.image, spec, 440, 21, false);

    const auto result =
        measure::read_measure(crop, test::make_context(spec), measure::ReadOptions{});
    REQUIRE(result.ok());
    const measure::MeasureData& data = result.value();
    INFO("abstain=" << (data.abstain ? data.abstain->reason : "none")
                    << " beats=" << data.beats.size());
    for (const measure::Warning& warning : data.warnings) {
        WARN("warning=" << warning.code << ": " << warning.message);
    }
    REQUIRE_FALSE(data.abstain.has_value());
    REQUIRE(data.beats.size() == 4);
    CHECK(total_ticks(data.beats) == kBarTicks);
    CHECK(data.beats[0].duration_ticks == 240);
    CHECK(data.beats[1].duration_ticks == 240);
    CHECK(data.beats[2].duration_ticks == kTicksPerBeat);
    CHECK(data.beats[3].duration_ticks == 2 * kTicksPerBeat);
    REQUIRE(data.beats[0].notes.size() == 1);
    CHECK(data.beats[0].notes[0].string == 1);
    CHECK(data.beats[0].notes[0].fret == 3);
    CHECK(data.beats[3].notes[0].fret == 2);
    CHECK_FALSE(data.evidence.empty());  // head/stem/beam/tab_digit 证据供 overlay 直接画
}
