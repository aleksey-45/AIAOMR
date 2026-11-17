// M3-TAB：合成裁片工厂 + measure 内部工具（TAB 线位校验/命名/统计）单元测试。
#include <cmath>
#include <limits>
#include <string>
#include <utility>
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
    REQUIRE(crop.staff_lines.size() == 5);
    REQUIRE(crop.tab_lines.size() == 4);
    const int tab_top = spec.staff_top + 4 * spec.staff_gap_px + spec.tab_top_gap_px;
    for (int string = 0; string < 4; ++string) {
        CHECK(crop.tab_lines[static_cast<std::size_t>(string)] ==
              static_cast<float>(tab_top + string * spec.tab_gap_px));
    }
    // 背景白、弦线黑；TAB 线位都落在裁片内。
    CHECK(crop.image.pixel(1, 1)[0] == 255);
    const int tab_y = static_cast<int>(crop.tab_lines[1]);
    CHECK(crop.image.pixel(spec.width / 2, tab_y)[0] == 0);
    for (const float y : crop.tab_lines) {
        CHECK(y >= 0.0f);
        CHECK(y <= static_cast<float>(crop.image.height));
    }
    CHECK_FALSE(crop.tab_lines.empty());
    // 工厂的 context 契约：只有 strings/video_scale（TAB-only，不含拍号/ticks）。
    const measure::MeasureContext context = test::make_context(spec);
    CHECK(context.strings == 4);
    CHECK_FALSE(context.video_scale);
}

TEST_CASE("measure synthetic: 品数/括号/滑弦画到裁片，数字是独立墨迹", "[measure][synthetic]") {
    test::CropSpec spec;
    spec.frets = {test::FretSpec{1, 120, 5, false}, test::FretSpec{2, 240, 3, true}};
    spec.slides = {test::SlideSpec{3, 360}};
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    // 品数数字是画在弦位上的实心墨迹（弦线在数字处被擦断，数字本身独立可扫）。
    const int line_y = test::tab_line_of(spec, 1);
    int dark = 0;
    for (int y = line_y - test::digit_height_px(spec) / 2;
         y <= line_y + test::digit_height_px(spec) / 2; ++y) {
        for (int x = 120 - 6; x <= 120 + 6; ++x) {
            if (x >= 0 && y >= 0 && x < crop.image.width && y < crop.image.height &&
                crop.image.pixel(x, y)[0] < 128) {
                ++dark;
            }
        }
    }
    CHECK(dark > 0);
}

TEST_CASE("measure synthetic: 多格工厂 index 递增，read_all 输出 TAB 列", "[measure][synthetic]") {
    test::CropSpec spec;
    spec.frets = {test::FretSpec{1, 160, 4, false}};
    const std::vector<skeleton::MeasureCrop> crops = test::make_measure_crops(3, spec);
    REQUIRE(crops.size() == 3);
    for (std::size_t index = 0; index < crops.size(); ++index) {
        CHECK(crops[index].index == static_cast<int>(index) + 1);
    }
    const measure::MeasureResult result = test::read_all(crops);
    REQUIRE(result.measures.size() == 3);
    REQUIRE(result.frames.size() == 3);
    for (const measure::MeasureData& data : result.measures) {
        REQUIRE(data.columns.size() == 1);
        CHECK(data.columns.front().notes.front().fret == 4);
        CHECK_FALSE(data.abstain.has_value());
    }
    CHECK(result.frames.front().tab_lines.size() == 4);
}

TEST_CASE("measure internal: check_line_geometry 只校验 TAB 线位", "[measure][unit]") {
    const test::CropSpec spec;
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const measure::MeasureContext context = test::make_context(spec);

    CHECK(detail::check_line_geometry(crop.image, crop.tab_lines, context).status ==
          detail::LineCheck::kOk);

    CHECK(detail::check_line_geometry(crop.image, {}, context).status ==
          detail::LineCheck::kFatal);

    std::vector<float> non_monotonic = crop.tab_lines;
    std::swap(non_monotonic[0], non_monotonic[2]);
    CHECK(detail::check_line_geometry(crop.image, non_monotonic, context).status ==
          detail::LineCheck::kFatal);

    std::vector<float> outside = crop.tab_lines;
    outside.back() = static_cast<float>(crop.image.height + 100);
    CHECK(detail::check_line_geometry(crop.image, outside, context).status ==
          detail::LineCheck::kFatal);

    std::vector<float> non_finite = crop.tab_lines;
    non_finite.front() = std::numeric_limits<float>::quiet_NaN();
    CHECK(detail::check_line_geometry(crop.image, non_finite, context).status ==
          detail::LineCheck::kFatal);

    measure::MeasureContext fewer_strings = context;
    fewer_strings.strings = 6;
    const detail::LineGeometry mismatch =
        detail::check_line_geometry(crop.image, crop.tab_lines, fewer_strings);
    CHECK(mismatch.status == detail::LineCheck::kAbstain);
    CHECK(mismatch.reason == "tab_strings_mismatch");
}

TEST_CASE("measure internal: overlay_file_name 格式", "[measure][unit]") {
    CHECK(detail::overlay_file_name(1) == "measure_001.overlay.png");
    CHECK(detail::overlay_file_name(7) == "measure_007.overlay.png");
    CHECK(detail::overlay_file_name(123) == "measure_123.overlay.png");
}

TEST_CASE("measure internal: summarize 计数 cells/columns/notes/abstained", "[measure][unit]") {
    measure::MeasureResult result;
    measure::MeasureData first;
    first.index = 1;
    measure::TabColumn chord;
    chord.x_ratio = 0.25f;
    chord.notes.push_back(measure::TabNote{1, 0, false, false});
    chord.notes.push_back(measure::TabNote{2, 3, true, false});
    first.columns.push_back(chord);
    measure::TabColumn single;
    single.x_ratio = 0.75f;
    single.notes.push_back(measure::TabNote{3, 7, false, true});
    first.columns.push_back(single);
    result.measures.push_back(first);

    measure::MeasureData second;
    second.index = 2;
    second.abstain = measure::Abstain{"tab_scan_unavailable"};
    result.measures.push_back(second);

    const detail::ResultSummary summary = detail::summarize(result);
    CHECK(summary.cells == 2);
    CHECK(summary.columns == 2);
    CHECK(summary.notes == 3);
    CHECK(summary.abstained == 1);
}
