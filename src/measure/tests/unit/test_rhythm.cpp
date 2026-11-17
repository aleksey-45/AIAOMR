// M3c：五线谱节奏几何单元测试（合成裁片）。覆盖计划 §4.2 子集：
// 四分/八分/十六分（符尾或横梁）、二分/全音符（空心/无符干）、附点、全/二分/四分/八分休止、
// 全小节休止条、连音弧（tie vs slur）、错误输入、判不准/不支持路径、确定性。
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../../rhythm.hpp"
#include "../staff_synthetic.hpp"
#include "../synthetic_page.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;

namespace {

constexpr int kTicksPerBeat = 480;
constexpr int kBarTicks = 1920;

// 合成裁片 + 4/4 上下文；所有字形画在五线带内（线位 12/30/48/66/84）。
measure::RhythmReport read(const skeleton::MeasureCrop& crop) {
    measure::MeasureContext context = test::make_context(test::CropSpec{});
    context.ticks_per_beat = kTicksPerBeat;
    context.beats_per_measure = 4;
    const auto result = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg, context,
                                               measure::ReadOptions{});
    if (!result.ok()) {
        FAIL("detect_rhythm failed: " << result.error().message);
    }
    const measure::RhythmReport& report = result.value();
    if (report.status != measure::RhythmStatus::kOk) {
        std::string kinds;
        for (const measure::Evidence& evidence : report.evidence) {
            kinds += evidence.kind;
            kinds += "(" + std::to_string(evidence.box.x) + "," +
                     std::to_string(evidence.box.y) + "," + std::to_string(evidence.box.width) +
                     "x" + std::to_string(evidence.box.height) + ") ";
        }
        FAIL("status=" << static_cast<int>(report.status) << " reason=" << report.reason
                       << " events=" << report.events.size() << " evidence=[" << kinds << "]");
    }
    return result.value();
}

skeleton::MeasureCrop blank_crop() {
    return test::make_measure_crop(test::CropSpec{});
}

skeleton::MeasureCrop quarter_crop() {
    skeleton::MeasureCrop crop = blank_crop();
    test::CropSpec spec;
    test::draw_filled_head(crop.image, spec, 80, 21);
    test::draw_stem(crop.image, spec, 80, 21, false);
    return crop;
}

}  // namespace

TEST_CASE("rhythm synthetic: 实心符头 + 符干 = 四分音符", "[measure][rhythm]") {
    const measure::RhythmReport report = read(quarter_crop());
    CHECK(report.status == measure::RhythmStatus::kOk);
    REQUIRE(report.events.size() == 1);
    const measure::RhythmEvent& event = report.events.front();
    CHECK_FALSE(event.rest);
    CHECK_FALSE(event.dotted);
    CHECK(event.flags == 0);
    CHECK_FALSE(event.beamed);
    CHECK(event.duration_ticks == kTicksPerBeat);
    CHECK(event.onset_tick == 0);
    CHECK(std::abs(event.x_center - 80) <= 3);
    CHECK(report.duration_ticks_sum == kTicksPerBeat);
}

TEST_CASE("rhythm synthetic: 符尾钩 1/2 层 -> 八分/十六分", "[measure][rhythm]") {
    SECTION("单钩 = 八分") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_filled_head(crop.image, spec, 80, 21);
        const int stem_x = test::draw_stem(crop.image, spec, 80, 21, false);
        test::draw_flags(crop.image, spec, stem_x, 79, false, 1);
        const measure::RhythmReport report = read(crop);
        REQUIRE(report.status == measure::RhythmStatus::kOk);
        REQUIRE(report.events.size() == 1);
        CHECK(report.events.front().flags == 1);
        CHECK(report.events.front().duration_ticks == kTicksPerBeat / 2);
    }
    SECTION("双钩 = 十六分") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_filled_head(crop.image, spec, 80, 21);
        const int stem_x = test::draw_stem(crop.image, spec, 80, 21, false);
        test::draw_flags(crop.image, spec, stem_x, 79, false, 2);
        const measure::RhythmReport report = read(crop);
        REQUIRE(report.status == measure::RhythmStatus::kOk);
        REQUIRE(report.events.size() == 1);
        CHECK(report.events.front().flags == 2);
        CHECK(report.events.front().duration_ticks == kTicksPerBeat / 4);
    }
}

TEST_CASE("rhythm synthetic: 横梁层数 -> 十六分", "[measure][rhythm]") {
    skeleton::MeasureCrop crop = blank_crop();
    test::CropSpec spec;
    test::draw_filled_head(crop.image, spec, 80, 21);
    test::draw_filled_head(crop.image, spec, 170, 21);
    const int stem_left = test::draw_stem(crop.image, spec, 80, 21, false);
    const int stem_right = test::draw_stem(crop.image, spec, 170, 21, false);
    // 两条平行横梁 = 十六分音符组。
    test::draw_beam(crop.image, spec, stem_left, 79, stem_right, 79);
    test::draw_beam(crop.image, spec, stem_left, 71, stem_right, 71);
    const measure::RhythmReport report = read(crop);
    REQUIRE(report.status == measure::RhythmStatus::kOk);
    REQUIRE(report.events.size() == 2);
    for (const measure::RhythmEvent& event : report.events) {
        CHECK(event.flags == 2);
        CHECK(event.beamed);
        CHECK(event.duration_ticks == kTicksPerBeat / 4);
    }
    CHECK(report.events[0].onset_tick == 0);
    CHECK(report.events[1].onset_tick == kTicksPerBeat / 4);
}

TEST_CASE("rhythm synthetic: 空心符头 = 二分音符；无符干空心 = 全音符", "[measure][rhythm]") {
    SECTION("空心 + 符干 = 二分") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_hollow_head(crop.image, spec, 80, 21, false);
        test::draw_stem(crop.image, spec, 80, 21, false);
        const measure::RhythmReport report = read(crop);
        REQUIRE(report.status == measure::RhythmStatus::kOk);
        REQUIRE(report.events.size() == 1);
        CHECK(report.events.front().duration_ticks == kTicksPerBeat * 2);
        CHECK(report.events.front().flags == 0);
    }
    SECTION("空心无符干 = 全音符（整小节）") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_hollow_head(crop.image, spec, 80, 21, true);
        const measure::RhythmReport report = read(crop);
        REQUIRE(report.status == measure::RhythmStatus::kOk);
        REQUIRE(report.events.size() == 1);
        CHECK(report.events.front().duration_ticks == kBarTicks);
    }
}

TEST_CASE("rhythm synthetic: 附点把时值乘 3/2", "[measure][rhythm]") {
    skeleton::MeasureCrop crop = blank_crop();
    test::CropSpec spec;
    test::draw_filled_head(crop.image, spec, 80, 21);
    test::draw_stem(crop.image, spec, 80, 21, false);
    test::draw_dot(crop.image, spec, 80 + test::px(spec, 0.75), 21);
    const measure::RhythmReport report = read(crop);
    REQUIRE(report.status == measure::RhythmStatus::kOk);
    REQUIRE(report.events.size() == 1);
    CHECK(report.events.front().dotted);
    CHECK(report.events.front().duration_ticks == kTicksPerBeat * 3 / 2);
}

TEST_CASE("rhythm synthetic: 二分/全休止（矩形贴线）", "[measure][rhythm]") {
    SECTION("全休止挂在第二线下方") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_rect_rest(crop.image, spec, 120, 30);
        const measure::RhythmReport report = read(crop);
        REQUIRE(report.status == measure::RhythmStatus::kOk);
        REQUIRE(report.events.size() == 1);
        CHECK(report.events.front().rest);
        CHECK(report.events.front().duration_ticks == kBarTicks);
    }
    SECTION("二分休止坐在中线") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_rect_rest(crop.image, spec, 120, 48 - std::max(2, test::px(spec, 0.42)) + 1);
        const measure::RhythmReport report = read(crop);
        REQUIRE(report.status == measure::RhythmStatus::kOk);
        REQUIRE(report.events.size() == 1);
        CHECK(report.events.front().rest);
        CHECK(report.events.front().duration_ticks == kTicksPerBeat * 2);
    }
}

TEST_CASE("rhythm synthetic: 四分/八分休止字形", "[measure][rhythm]") {
    SECTION("四分休止 = 竖长折线") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_quarter_rest(crop.image, spec, 80, 52);
        const measure::RhythmReport report = read(crop);
        REQUIRE(report.status == measure::RhythmStatus::kOk);
        REQUIRE(report.events.size() == 1);
        CHECK(report.events.front().rest);
        CHECK(report.events.front().duration_ticks == kTicksPerBeat);
    }
    SECTION("八分休止 = 圆点 + 斜钩") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_eighth_rest(crop.image, spec, 80, 40);
        const measure::RhythmReport report = read(crop);
        REQUIRE(report.status == measure::RhythmStatus::kOk);
        REQUIRE(report.events.size() == 1);
        CHECK(report.events.front().rest);
        CHECK(report.events.front().duration_ticks == kTicksPerBeat / 2);
    }
}

TEST_CASE("rhythm synthetic: 多小节休止条 = 整小节休止", "[measure][rhythm]") {
    skeleton::MeasureCrop crop = blank_crop();
    test::CropSpec spec;
    // 贯穿 75% 裁片宽、高 0.5 格；落在五线内。
    test::fill_rect_px(crop.image, 40, 48, 240, std::max(2, test::px(spec, 0.5)), 0);
    const measure::RhythmReport report = read(crop);
    REQUIRE(report.status == measure::RhythmStatus::kOk);
    REQUIRE(report.events.size() == 1);
    CHECK(report.events.front().rest);
    CHECK(report.events.front().duration_ticks == kBarTicks);
}

TEST_CASE("rhythm synthetic: 同高相邻符头 + 弧 = tie", "[measure][rhythm]") {
    skeleton::MeasureCrop crop = blank_crop();
    test::CropSpec spec;
    test::draw_filled_head(crop.image, spec, 80, 21);
    test::draw_filled_head(crop.image, spec, 200, 21);
    test::draw_stem(crop.image, spec, 80, 21, false);
    test::draw_stem(crop.image, spec, 200, 21, false);
    test::draw_tie_arc(crop.image, spec, 80, 200, 21, /*above=*/true);
    const measure::RhythmReport report = read(crop);
    REQUIRE(report.status == measure::RhythmStatus::kOk);
    REQUIRE(report.events.size() == 2);
    CHECK(report.events[0].tie_out);
    CHECK(report.events[1].tie_in);
    bool has_tie_evidence = false;
    for (const measure::Evidence& evidence : report.evidence) {
        has_tie_evidence = has_tie_evidence || evidence.kind == "tie";
    }
    CHECK(has_tie_evidence);
}

TEST_CASE("rhythm synthetic: 不同高相邻符头 + 弧只记 slur 证据", "[measure][rhythm]") {
    skeleton::MeasureCrop crop = blank_crop();
    test::CropSpec spec;
    test::draw_filled_head(crop.image, spec, 80, 21);
    test::draw_filled_head(crop.image, spec, 200, 39);
    test::draw_stem(crop.image, spec, 80, 21, false);
    test::draw_stem(crop.image, spec, 200, 39, false);
    test::draw_tie_arc(crop.image, spec, 80, 200, 21, /*above=*/true);
    const measure::RhythmReport report = read(crop);
    REQUIRE(report.status == measure::RhythmStatus::kOk);
    bool has_slur = false;
    for (const measure::Evidence& evidence : report.evidence) {
        has_slur = has_slur || evidence.kind == "slur";
    }
    CHECK(has_slur);
    for (const measure::RhythmEvent& event : report.events) {
        CHECK_FALSE(event.tie_in);
        CHECK_FALSE(event.tie_out);
    }
}

TEST_CASE("rhythm: 空裁片/非法输入返回错误，判不准返回 abstain", "[measure][rhythm]") {
    SECTION("空图") {
        skeleton::MeasureCrop crop = blank_crop();
        crop.image = common::Image{};
        measure::MeasureContext context = test::make_context(test::CropSpec{});
        const auto result = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg, context,
                                           measure::ReadOptions{});
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kMeasureFailed);
    }
    SECTION("线数不是 5") {
        skeleton::MeasureCrop crop = blank_crop();
        crop.staff_lines.pop_back();
        measure::MeasureContext context = test::make_context(test::CropSpec{});
        const auto result = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg, context,
                                           measure::ReadOptions{});
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kMeasureFailed);
    }
    SECTION("空五线谱 = 无节奏事件，abstain") {
        measure::MeasureContext context = test::make_context(test::CropSpec{});
        const auto result =
            measure::detect_rhythm(blank_crop().image, blank_crop().staff_lines, blank_crop().deg,
                                       context, measure::ReadOptions{});
        REQUIRE(result.ok());
        CHECK(result.value().status == measure::RhythmStatus::kAbstain);
        CHECK(result.value().reason == "no_rhythm_events");
        CHECK(result.value().events.empty());
    }
    SECTION("实心符头无符干 = 判不准，不猜时值") {
        skeleton::MeasureCrop crop = blank_crop();
        test::CropSpec spec;
        test::draw_filled_head(crop.image, spec, 80, 21);
        measure::MeasureContext context = test::make_context(spec);
        const auto result = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg, context,
                                           measure::ReadOptions{});
        REQUIRE(result.ok());
        CHECK(result.value().status == measure::RhythmStatus::kAbstain);
        CHECK(result.value().reason == "head_without_stem");
    }
}

TEST_CASE("rhythm synthetic: 多声部显式不支持", "[measure][rhythm]") {
    skeleton::MeasureCrop crop = blank_crop();
    test::CropSpec spec;
    // 同 x 附近两支方向相反的符干，各自接着一个符头 = 两个声部。
    test::draw_filled_head(crop.image, spec, 73, 21);
    test::draw_filled_head(crop.image, spec, 77, 75);
    test::fill_rect_px(crop.image, 73, 21, 1, 33, 0);   // 低声部：干朝下
    test::fill_rect_px(crop.image, 77, 47, 1, 29, 0);   // 高声部：干朝上
    measure::MeasureContext context = test::make_context(spec);
    const auto result = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg, context,
                                           measure::ReadOptions{});
    REQUIRE(result.ok());
    CHECK(result.value().status == measure::RhythmStatus::kUnsupported);
    CHECK(result.value().reason == "multi_voice_unsupported");
}

TEST_CASE("rhythm: 同输入两跑结果逐字节一致", "[measure][rhythm]") {
    const skeleton::MeasureCrop crop = quarter_crop();
    const measure::RhythmReport first = read(crop);
    const measure::RhythmReport second = read(crop);
    CHECK(common::write_json_string(measure::to_json(first)) ==
          common::write_json_string(measure::to_json(second)));
}
