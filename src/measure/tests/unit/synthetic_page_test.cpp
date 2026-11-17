// M3a：合成裁片工厂 + measure 内部工具（几何校验/命名/统计）单元测试。
#include <cmath>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../../internal.hpp"
#include "../synthetic_page.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;
namespace detail = aiaomr::measure::detail;

TEST_CASE("measure synthetic: 工厂画白底 + 五线 + TAB 弦线", "[measure][synthetic]") {
    test::CropSpec spec;
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    CHECK(crop.index == 1);
    CHECK(crop.deg == spec.deg);
    CHECK(crop.image.width == spec.width);
    CHECK(crop.image.height == spec.height);
    CHECK(crop.image.channels == 3);
    CHECK(common::validate_image(crop.image).ok());
    CHECK(crop.multi_rest_count == 1);
    CHECK(crop.box.width == spec.width);
    CHECK(crop.box.height == spec.height);

    REQUIRE(crop.staff_lines.size() == 5);
    REQUIRE(crop.tab_lines.size() == 4);
    for (int line = 0; line < 5; ++line) {
        CHECK(crop.staff_lines[static_cast<std::size_t>(line)] ==
              static_cast<float>(spec.staff_top + line * spec.staff_gap_px));
    }
    const int tab_top = spec.staff_top + 4 * spec.staff_gap_px + spec.tab_top_gap_px;
    for (int string = 0; string < 4; ++string) {
        CHECK(crop.tab_lines[static_cast<std::size_t>(string)] ==
              static_cast<float>(tab_top + string * spec.tab_gap_px));
    }
    // 背景白、弦线黑；线位都落在裁片内。
    CHECK(crop.image.pixel(1, 1)[0] == 255);
    const int staff_y = static_cast<int>(crop.staff_lines[2]);
    CHECK(crop.image.pixel(spec.width / 2, staff_y)[0] == 0);
    for (const float y : crop.staff_lines) {
        CHECK(y >= 0.0f);
        CHECK(y <= static_cast<float>(crop.image.height));
    }
    for (const float y : crop.tab_lines) {
        CHECK(y >= 0.0f);
        CHECK(y <= static_cast<float>(crop.image.height));
    }
}

TEST_CASE("measure synthetic: 数字/符头占位在 M3a 是空实现，不改变像素", "[measure][synthetic]") {
    test::CropSpec plain;
    test::CropSpec with_placeholder;
    with_placeholder.draw_placeholder_glyphs = true;
    const skeleton::MeasureCrop first = test::make_measure_crop(plain);
    const skeleton::MeasureCrop second = test::make_measure_crop(with_placeholder);
    CHECK(first.image.pixels == second.image.pixels);
    CHECK(first.staff_lines == second.staff_lines);
    CHECK(first.tab_lines == second.tab_lines);
}

TEST_CASE("measure synthetic: 多格工厂 index 递增，read_all 全 abstain", "[measure][synthetic]") {
    const std::vector<skeleton::MeasureCrop> crops =
        test::make_measure_crops(3, test::CropSpec{});
    REQUIRE(crops.size() == 3);
    for (std::size_t index = 0; index < crops.size(); ++index) {
        CHECK(crops[index].index == static_cast<int>(index) + 1);
    }
    const measure::MeasureResult result = test::read_all(crops);
    REQUIRE(result.measures.size() == 3);
    for (const measure::MeasureData& data : result.measures) {
        REQUIRE(data.abstain.has_value());
        CHECK(data.abstain->reason == "rhythm_not_implemented");
        CHECK(data.beats.empty());
    }
    // 工厂的 context 契约：4 弦、4/4、480 tick/拍。
    const measure::MeasureContext context = test::make_context(test::CropSpec{});
    CHECK(context.strings == 4);
    CHECK(context.ticks_per_beat == 480);
    CHECK(context.beats_per_measure == 4);
    CHECK_FALSE(context.video_scale);
    CHECK(context.deg > 0.0f);
}

TEST_CASE("measure internal: check_line_geometry 分类", "[measure][unit]") {
    const test::CropSpec spec;
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const measure::MeasureContext context = test::make_context(spec);

    CHECK(detail::check_line_geometry(crop.image, crop.staff_lines, crop.tab_lines, context).status == detail::LineCheck::kOk);

    skeleton::MeasureCrop no_staff = crop;
    no_staff.staff_lines.clear();
    CHECK(detail::check_line_geometry(no_staff.image, no_staff.staff_lines, no_staff.tab_lines, context).status == detail::LineCheck::kFatal);

    skeleton::MeasureCrop no_tab = crop;
    no_tab.tab_lines.clear();
    CHECK(detail::check_line_geometry(no_tab.image, no_tab.staff_lines, no_tab.tab_lines, context).status == detail::LineCheck::kFatal);

    skeleton::MeasureCrop non_monotonic = crop;
    std::swap(non_monotonic.tab_lines[0], non_monotonic.tab_lines[2]);
    CHECK(detail::check_line_geometry(non_monotonic.image, non_monotonic.staff_lines, non_monotonic.tab_lines, context).status ==
          detail::LineCheck::kFatal);

    skeleton::MeasureCrop outside = crop;
    outside.tab_lines.back() = static_cast<float>(outside.image.height + 100);
    CHECK(detail::check_line_geometry(outside.image, outside.staff_lines, outside.tab_lines, context).status == detail::LineCheck::kFatal);

    measure::MeasureContext fewer_strings = context;
    fewer_strings.strings = 6;
    const detail::LineGeometry mismatch = detail::check_line_geometry(crop.image, crop.staff_lines, crop.tab_lines, fewer_strings);
    CHECK(mismatch.status == detail::LineCheck::kAbstain);
    CHECK(mismatch.reason == "tab_strings_mismatch");
}

TEST_CASE("measure internal: overlay_file_name 格式", "[measure][unit]") {
    CHECK(detail::overlay_file_name(1) == "measure_001.overlay.png");
    CHECK(detail::overlay_file_name(7) == "measure_007.overlay.png");
    CHECK(detail::overlay_file_name(123) == "measure_123.overlay.png");
}

TEST_CASE("measure internal: summarize 计数 beats/notes/abstained", "[measure][unit]") {
    measure::MeasureResult result;
    measure::MeasureData first;
    first.index = 1;
    measure::Beat chord;
    chord.tick = 0;
    chord.duration_ticks = 480;
    chord.notes.push_back(measure::Note{0, 480, 1, 0, false, false});
    chord.notes.push_back(measure::Note{0, 480, 2, 3, false, false});
    first.beats.push_back(chord);
    measure::Beat rest;
    rest.tick = 480;
    rest.duration_ticks = 480;
    rest.rest = true;
    first.beats.push_back(rest);
    result.measures.push_back(first);

    measure::MeasureData second;
    second.index = 2;
    second.abstain = measure::Abstain{"not_implemented"};
    result.measures.push_back(second);

    const detail::ResultSummary summary = detail::summarize(result);
    CHECK(summary.measures == 2);
    CHECK(summary.beats == 2);
    CHECK(summary.notes == 2);
    CHECK(summary.abstained == 1);
}
