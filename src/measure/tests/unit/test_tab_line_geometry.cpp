// P0-4：TAB 单线/空线位不得触发空 vector 下标或负 reserve 下溢；0/1 条线统一返回
// missing_tab_lines（Error），2 条线按既有语义可估弦距并检查弦数。
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../internal.hpp"
#include "../../tab/tab_digits_internal.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::measure::detail;

namespace {

common::Image white_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    return image;
}

measure::MeasureContext context_with_strings(int strings) {
    measure::MeasureContext context;
    context.strings = strings;
    return context;
}

} // namespace

TEST_CASE("tab spacing: 少于两条弦线安全返回 0", "[measure][tab][geometry]") {
    CHECK(detail::tab_spacing(std::vector<float>{}) == 0.0);
    CHECK(detail::tab_spacing(std::vector<float>{20.0f}) == 0.0);
    CHECK(detail::tab_spacing(std::vector<float>{20.0f, 49.0f}) == Catch::Approx(29.0));
    CHECK(detail::tab_spacing(std::vector<float>{20.0f, 49.0f, 78.0f}) == Catch::Approx(29.0));
}

TEST_CASE("check_line_geometry: 0/1 条 TAB 线返回 missing_tab_lines", "[measure][tab][geometry]") {
    const common::Image image = white_image(120, 120);
    const std::vector<std::vector<float>> too_few = {std::vector<float>{},
                                                     std::vector<float>{20.0f}};
    for (const std::vector<float>& lines : too_few) {
        const detail::LineGeometry geometry =
            detail::check_line_geometry(image, lines, context_with_strings(4));
        CHECK(geometry.status == detail::LineCheck::kFatal);
        CHECK(geometry.reason == "missing_tab_lines");
    }

    // 两条线可估弦距：弦数一致走 kOk，弦数不一致保持既有 kAbstain 语义。
    const std::vector<float> two = {20.0f, 49.0f};
    const detail::LineGeometry ok =
        detail::check_line_geometry(image, two, context_with_strings(2));
    CHECK(ok.status == detail::LineCheck::kOk);
    CHECK(ok.reason.empty());
    const detail::LineGeometry mismatch =
        detail::check_line_geometry(image, two, context_with_strings(4));
    CHECK(mismatch.status == detail::LineCheck::kAbstain);
    CHECK(mismatch.reason == "tab_strings_mismatch");
}

TEST_CASE("read_measure: 0/1 条 TAB 线返回错误且不崩溃", "[measure][tab][geometry][api]") {
    const measure::ReadOptions options;
    const std::vector<std::vector<float>> too_few = {std::vector<float>{},
                                                     std::vector<float>{49.0f}};
    for (const std::vector<float>& lines : too_few) {
        skeleton::MeasureInput crop;
        crop.index = 1;
        crop.deg = 20.0f;
        crop.image = white_image(120, 120);
        crop.tab_lines = lines;
        const auto result = measure::read_measure(crop, context_with_strings(4), options);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kMeasureFailed);
        CHECK(result.error().message.find("missing_tab_lines") != std::string::npos);
    }

    // 两条线 + 空白裁片：不崩，走既有 blank_crop 弃权路径。
    skeleton::MeasureInput crop;
    crop.index = 2;
    crop.deg = 20.0f;
    crop.image = white_image(120, 120);
    crop.tab_lines = {20.0f, 49.0f};
    const auto result = measure::read_measure(crop, context_with_strings(2), options);
    REQUIRE(result.ok());
    REQUIRE(result.value().abstain.has_value());
    CHECK(result.value().abstain->reason == "blank_crop");
}
