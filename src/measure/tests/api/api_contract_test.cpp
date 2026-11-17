// M3a：measure API 契约测试（合法/非法输入、abstain 语义、确定性）。
#include <limits>
#include <string>
#include <utility>

#include "catch_amalgamated.hpp"

#include "../synthetic_page.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;

namespace {

skeleton::MeasureCrop valid_crop() { return test::make_measure_crop(test::CropSpec{}); }

void require_failed_with_measure_code(const common::Result<measure::MeasureData>& result) {
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kMeasureFailed);
    CHECK(std::string(common::error_code_name(result.error().code)) == "E_MEASURE_FAILED");
    CHECK(result.error().message.rfind("measure: ", 0) == 0);
}

}  // namespace

TEST_CASE("measure api: 合法裁片 -> abstain rhythm_not_implemented，不造假 beats", "[measure][api]") {
    const skeleton::MeasureCrop crop = valid_crop();
    const measure::MeasureContext context = test::make_context(test::CropSpec{});
    const auto result = measure::read_measure(crop, context, measure::ReadOptions{});
    REQUIRE(result.ok());
    const auto& data = result.value();
    CHECK(data.index == 1);
    CHECK(data.expanded_index == 1);
    CHECK(data.beats.empty());
    CHECK(data.evidence.empty());
    REQUIRE(data.abstain.has_value());
    CHECK(data.abstain->reason == "rhythm_not_implemented");
}

TEST_CASE("measure api: 空图 -> E_MEASURE_FAILED", "[measure][api]") {
    skeleton::MeasureCrop crop = valid_crop();
    crop.image = common::Image{};
    require_failed_with_measure_code(
        measure::read_measure(crop, test::make_context(test::CropSpec{}),
                              measure::ReadOptions{}));
}

TEST_CASE("measure api: 非法图像通道 -> E_MEASURE_FAILED", "[measure][api]") {
    skeleton::MeasureCrop crop = valid_crop();
    // 2 通道不是 common::Image 支持的格式（1/3 通道）。
    crop.image.channels = 2;
    crop.image.pixels.assign(
        static_cast<std::size_t>(crop.image.width) * static_cast<std::size_t>(crop.image.height) * 2,
        0);
    require_failed_with_measure_code(
        measure::read_measure(crop, test::make_context(test::CropSpec{}),
                              measure::ReadOptions{}));
}

TEST_CASE("measure api: deg<=0 -> E_MEASURE_FAILED", "[measure][api]") {
    const measure::ReadOptions options;
    measure::MeasureContext context = test::make_context(test::CropSpec{});
    SECTION("context.deg=0") {
        context.deg = 0.0f;
        require_failed_with_measure_code(measure::read_measure(valid_crop(), context, options));
    }
    SECTION("context.deg<0") {
        context.deg = -18.0f;
        require_failed_with_measure_code(measure::read_measure(valid_crop(), context, options));
    }
    SECTION("crop.deg=0") {
        skeleton::MeasureCrop crop = valid_crop();
        crop.deg = 0.0f;
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
}

TEST_CASE("measure api: 上下文非法 -> E_MEASURE_FAILED", "[measure][api]") {
    const measure::ReadOptions options;
    const skeleton::MeasureCrop crop = valid_crop();
    SECTION("strings") {
        measure::MeasureContext context = test::make_context(test::CropSpec{});
        context.strings = 0;
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("ticks_per_beat") {
        measure::MeasureContext context = test::make_context(test::CropSpec{});
        context.ticks_per_beat = 0;
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("beats_per_measure") {
        measure::MeasureContext context = test::make_context(test::CropSpec{});
        context.beats_per_measure = 0;
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
}

TEST_CASE("measure api: 线位非法 -> E_MEASURE_FAILED", "[measure][api]") {
    const measure::ReadOptions options;
    const measure::MeasureContext context = test::make_context(test::CropSpec{});
    SECTION("缺 staff_lines") {
        skeleton::MeasureCrop crop = valid_crop();
        crop.staff_lines.clear();
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("缺 tab_lines") {
        skeleton::MeasureCrop crop = valid_crop();
        crop.tab_lines.clear();
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("非单调") {
        skeleton::MeasureCrop crop = valid_crop();
        std::swap(crop.tab_lines[0], crop.tab_lines[1]);
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("越界") {
        skeleton::MeasureCrop crop = valid_crop();
        crop.staff_lines.front() = -100.0f;
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("NaN") {
        skeleton::MeasureCrop crop = valid_crop();
        crop.tab_lines.front() = std::numeric_limits<float>::quiet_NaN();
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
}

TEST_CASE("measure api: 弦数与 tab_lines 不匹配 -> Abstain 而不是错误", "[measure][api]") {
    measure::MeasureContext context = test::make_context(test::CropSpec{});
    context.strings = 2;   // 合成裁片画了 4 根 TAB 弦
    const auto result =
        measure::read_measure(valid_crop(), context, measure::ReadOptions{});
    REQUIRE(result.ok());
    REQUIRE(result.value().abstain.has_value());
    CHECK(result.value().abstain->reason == "tab_strings_mismatch");
    CHECK(result.value().beats.empty());
    CHECK(result.value().index == 1);
}

TEST_CASE("measure api: enable_ai_review=true 记 warning 且仍 abstain", "[measure][api]") {
    measure::ReadOptions options;
    options.enable_ai_review = true;
    const auto result =
        measure::read_measure(valid_crop(), test::make_context(test::CropSpec{}), options);
    REQUIRE(result.ok());
    REQUIRE(result.value().abstain.has_value());
    CHECK(result.value().abstain->reason == "rhythm_not_implemented");
    REQUIRE(result.value().warnings.size() == 1);
    CHECK(result.value().warnings.front().code == "ai_review_unsupported");
}

TEST_CASE("measure api: 同输入两次 to_json 一致", "[measure][api]") {
    const skeleton::MeasureCrop crop = valid_crop();
    const measure::MeasureContext context = test::make_context(test::CropSpec{});
    const auto first = measure::read_measure(crop, context, measure::ReadOptions{});
    const auto second = measure::read_measure(crop, context, measure::ReadOptions{});
    REQUIRE(first.ok());
    REQUIRE(second.ok());
    CHECK(common::write_json_string(measure::to_json(first.value())) ==
          common::write_json_string(measure::to_json(second.value())));
}
