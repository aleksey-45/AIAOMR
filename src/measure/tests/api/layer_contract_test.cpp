#include "catch_amalgamated.hpp"

#include <string>

#include "../synthetic_page.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

// measure 层输入契约：read_measure 只能消费小节级信息
// （image / tab_lines / deg / index + MeasureContext；staff_lines 不再使用）。
// 页面/全局字段（box/page/system/printed/multi_rest_count/header_clipped）改变时输出必须不变。
// 见 include/aiaomr/measure/api.hpp 的契约注释与 tools/check_layers.py。

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;

namespace {

skeleton::MeasureCrop with_forbidden_fields_changed(const skeleton::MeasureCrop& source,
                                                     int variant) {
    skeleton::MeasureCrop crop = source;
    crop.box = common::Rect{1000 + variant * 37, 2000 + variant * 11, 999, 777};
    crop.page = 7 + variant;
    crop.system = 9 + variant;
    crop.printed = 42 + variant;
    crop.multi_rest_count = 5 + variant;
    crop.header_clipped = (variant % 2) == 0;
    return crop;
}

}  // namespace

TEST_CASE("measure 契约: 页面/全局字段不影响 read_measure 输出", "[measure][contract]") {
    test::CropSpec spec;
    spec.width = 520;
    spec.frets = {test::FretSpec{/*string=*/1, /*x=*/60, /*fret=*/3},
                  test::FretSpec{/*string=*/2, /*x=*/61, /*fret=*/5},
                  test::FretSpec{/*string=*/1, /*x=*/300, /*fret=*/7, /*tied=*/true}};
    const skeleton::MeasureCrop base = test::make_measure_crop(spec);
    const measure::MeasureContext context = test::make_context(spec);
    const measure::ReadOptions options{};

    const auto first = measure::read_measure(base, context, options);
    REQUIRE(first.ok());
    const std::string reference = common::write_json_string(measure::to_json(first.value()));

    for (int variant = 1; variant <= 3; ++variant) {
        const skeleton::MeasureCrop changed = with_forbidden_fields_changed(base, variant);
        const auto other = measure::read_measure(changed, context, options);
        REQUIRE(other.ok());
        // 只改 box/page/system/printed/multi_rest_count/header_clipped，输出必须逐字节一致。
        CHECK(common::write_json_string(measure::to_json(other.value())) == reference);
    }
}

TEST_CASE("measure 契约: staff_lines 不参与读取（改动不应影响输出）", "[measure][contract]") {
    test::CropSpec spec;
    spec.width = 520;
    spec.frets = {test::FretSpec{/*string=*/3, /*x=*/120, /*fret=*/4}};
    skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const measure::MeasureContext context = test::make_context(spec);
    const auto reference = measure::read_measure(crop, context, measure::ReadOptions{});
    REQUIRE(reference.ok());
    crop.staff_lines.clear();   // 节奏层移出本层：staff_lines 不参与 TAB 读取
    const auto without_staff = measure::read_measure(crop, context, measure::ReadOptions{});
    REQUIRE(without_staff.ok());
    CHECK(common::write_json_string(measure::to_json(reference.value())) ==
          common::write_json_string(measure::to_json(without_staff.value())));
}

TEST_CASE("measure 契约: evidence 框在裁片坐标系内", "[measure][contract]") {
    test::CropSpec spec;
    spec.width = 520;
    spec.frets = {test::FretSpec{/*string=*/1, /*x=*/80, /*fret=*/7}};
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const auto result = measure::read_measure(crop, test::make_context(spec),
                                              measure::ReadOptions{});
    REQUIRE(result.ok());
    CHECK(!crop.image.empty());
    REQUIRE_FALSE(result.value().evidence.empty());
    for (const measure::Evidence& evidence : result.value().evidence) {
        CHECK(evidence.box.x >= 0);
        CHECK(evidence.box.y >= 0);
        CHECK(evidence.box.x1() <= crop.image.width);
        CHECK(evidence.box.y1() <= crop.image.height);
    }
}

TEST_CASE("measure 契约: 同一小节图不同 index 只改编号不改内容", "[measure][contract]") {
    test::CropSpec spec;
    spec.width = 520;
    spec.frets = {test::FretSpec{/*string=*/1, /*x=*/70, /*fret=*/2}};
    skeleton::MeasureCrop first = test::make_measure_crop(spec);
    first.index = 1;
    skeleton::MeasureCrop second = test::make_measure_crop(spec);
    second.index = 99;
    const auto a = measure::read_measure(first, test::make_context(spec), measure::ReadOptions{});
    const auto b = measure::read_measure(second, test::make_context(spec), measure::ReadOptions{});
    REQUIRE(a.ok());
    REQUIRE(b.ok());
    CHECK(a.value().index == 1);
    CHECK(b.value().index == 99);
    CHECK(a.value().columns.size() == b.value().columns.size());
    CHECK(a.value().columns.front().notes.front().fret == 2);
    CHECK(b.value().columns.front().notes.front().fret == 2);
}
