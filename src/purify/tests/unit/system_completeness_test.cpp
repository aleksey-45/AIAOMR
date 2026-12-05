// 两帧重叠回归：第一帧 M12–M16 完整、第二帧右侧少一节且上下白边多墨。
// 选帧必须按“小节覆盖”而不是“白边墨迹量”，否则第二帧会被误当成更完整。
#include "catch_amalgamated.hpp"

#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

#include "system_merge_fixture.hpp"

using namespace aiaomr::purify::test::system_merge;
using aiaomr::purify::detail::band_completeness;
using aiaomr::purify::detail::band_more_complete;
using aiaomr::purify::detail::BandCompleteness;
using aiaomr::purify::detail::FrameBands;

namespace {

constexpr int kTop = 80;
constexpr int kRightmostBarX = 504; // variant 1：70 + (3*127+53)%480

Image one_system_page() {
    Image image = blank_page(kWidth, 320);
    paint_system(image, kTop, kStaffSpacing, kTabSpacing, 1);
    return image;
}

// 第二帧：抹掉最右小节线（少一节），并加厚上下白边墨迹（旧判据会因此选它）。
Image clipped_but_inkier_second_frame() {
    Image image = one_system_page();
    for (int y = kTop - 20; y < kTop + 90; ++y) {
        for (int dx = 0; dx < 4; ++dx) {
            uint8_t* pixel = image.pixel(kRightmostBarX + dx, y);
            pixel[0] = 255;
            pixel[1] = 255;
            pixel[2] = 255;
        }
    }
    paint_dark(image, 0, kTop - 25, 30, 8);
    paint_dark(image, 0, kTop + 160, 30, 8);
    return image;
}

} // namespace

TEST_CASE("two-frame stitch: 内容同分时不因白边墨更多替换本帧", "[purify][system][completeness]") {
    const Image upper = one_system_page();
    Image lower = one_system_page();
    paint_dark(lower, 0, kTop - 25, 30, 8);
    paint_dark(lower, 0, kTop + 160, 30, 8);
    const StitchOutput out = run_stitch({upper, lower});

    int duplicates = 0;
    bool kept_upper = false;
    for (const PurifyWarning& warning : out.warnings) {
        if (warning.code != "system_duplicate_dropped") {
            continue;
        }
        ++duplicates;
        INFO(warning.message);
        kept_upper = warning.message.find("kept frame 0") != std::string::npos;
    }
    REQUIRE(duplicates == 1);
    CHECK(kept_upper);
}

TEST_CASE("two-frame stitch: 选小节更完整的一帧，不选白边墨更多的一帧",
          "[purify][system][completeness]") {
    const Image upper = one_system_page();
    const Image lower = clipped_but_inkier_second_frame();
    const StitchOutput out = run_stitch({upper, lower});

    int duplicates = 0;
    bool kept_upper = false;
    for (const PurifyWarning& warning : out.warnings) {
        if (warning.code != "system_duplicate_dropped") {
            continue;
        }
        ++duplicates;
        INFO(warning.message);
        kept_upper = warning.message.find("kept frame 0") != std::string::npos;
    }
    REQUIRE(duplicates == 1);
    CHECK(kept_upper);

    // 回归前提：第二帧白边墨更多（旧判据会选它），但小节覆盖更少。
    const FrameBands upper_bands = extract_bands(upper);
    const FrameBands lower_bands = extract_bands(lower);
    REQUIRE(upper_bands.bands.size() == 1);
    REQUIRE(lower_bands.bands.size() == 1);
    const BandCompleteness upper_score = band_completeness(
        upper_bands.bands[0], upper_bands.samples[0], upper_bands.sample_offsets[0]);
    const BandCompleteness lower_score = band_completeness(
        lower_bands.bands[0], lower_bands.samples[0], lower_bands.sample_offsets[0]);
    CHECK(upper_score.barline_count == 4);
    CHECK(lower_score.barline_count == 3);
    CHECK(lower_score.margin_ink > upper_score.margin_ink + 30);
    CHECK(band_more_complete(upper_score, lower_score));
}