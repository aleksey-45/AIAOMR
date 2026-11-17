#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../synthetic.hpp"
#include "../../deskew/estimate.hpp"

using namespace aiaomr::purify::test;
namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;

namespace {

recognition::ImageProfile profile_of(recognition::InputClass cls) {
    recognition::ImageProfile profile;
    profile.cls = cls;
    profile.provider = "test";
    return profile;
}

purify::PurifyOptions default_options() {
    purify::PurifyOptions options;
    options.max_side_px = 4096;
    return options;
}

std::size_t count_masked(const purify::Mask& mask) {
    std::size_t masked = 0;
    for (const uint8_t value : mask.bits) {
        if (value != 0) {
            ++masked;
        }
    }
    return masked;
}

bool has_warning(const purify::PurifiedSet& set, const std::string& code) {
    for (const auto& warning : set.report.warnings) {
        if (warning.code == code) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("purify P: 单页输出契约", "[purify][api]") {
    const auto image = make_music_page(640, 480);
    const auto result =
        purify::purify(image, profile_of(recognition::InputClass::kP), default_options());
    REQUIRE(result.ok());
    const auto& set = result.value();
    CHECK(set.report.cls == purify::PurifyClass::kP);
    CHECK(set.report.input_frames == 1);
    CHECK(set.report.output_pages == 1);
    REQUIRE(set.pages.size() == 1);
    const auto& page = set.pages.front();
    CHECK(page.index == 0);
    CHECK(page.source_id == "frame_000");
    CHECK(page.image.channels == 3);
    CHECK(std::max(page.image.width, page.image.height) <= 4096);
    CHECK(page.mask.width == page.image.width);
    CHECK(page.mask.height == page.image.height);
    CHECK(count_masked(page.mask) == 0);   // P 类不启用 UI 掩码
    CHECK(page.seams.empty());
    CHECK(page.content.width > 0);
    CHECK(page.content.height > 0);
    CHECK(page.content.x >= 0);
    CHECK(page.content.y >= 0);
    CHECK(page.content.x1() <= page.image.width);
    CHECK(page.content.y1() <= page.image.height);
    CHECK(set.report.duration_ms >= 0.0);
}

TEST_CASE("purify P: 多页保持输入顺序与稳定 source_id", "[purify][api]") {
    std::vector<common::Image> frames{make_music_page(320, 240), make_music_page(400, 300)};
    const auto result = purify::purify(std::span<const common::Image>(frames.data(), frames.size()),
                                       profile_of(recognition::InputClass::kP),
                                       default_options());
    REQUIRE(result.ok());
    const auto& set = result.value();
    REQUIRE(set.pages.size() == 2);
    CHECK(set.report.output_pages == 2);
    CHECK(set.pages[0].index == 0);
    CHECK(set.pages[1].index == 1);
    CHECK(set.pages[0].source_id == "frame_000");
    CHECK(set.pages[1].source_id == "frame_001");
    CHECK(set.pages[0].image.width == 320);
    CHECK(set.pages[1].image.width == 400);
}

TEST_CASE("purify P: max_side_px 只縮不放且 content 在页内", "[purify][api]") {
    auto options = default_options();
    options.max_side_px = 400;
    const auto image = make_music_page(1200, 600);
    const auto result = purify::purify(image, profile_of(recognition::InputClass::kP), options);
    REQUIRE(result.ok());
    const auto& page = result.value().pages.front();
    CHECK(std::max(page.image.width, page.image.height) == 400);
    CHECK(page.image.width <= 400);
    CHECK(page.image.height <= 400);
    CHECK(page.mask.width == page.image.width);
    CHECK(page.content.x1() <= page.image.width);
    CHECK(page.content.y1() <= page.image.height);

    // 小图不放大。
    const auto small = make_music_page(120, 90);
    const auto small_result =
        purify::purify(small, profile_of(recognition::InputClass::kP), options);
    REQUIRE(small_result.ok());
    CHECK(small_result.value().pages.front().image.width == 120);
    CHECK(small_result.value().pages.front().image.height == 90);
}

TEST_CASE("purify P: 同输入两跑逐字节一致", "[purify][api]") {
    const auto image = make_music_page(480, 360);
    const auto first =
        purify::purify(image, profile_of(recognition::InputClass::kP), default_options());
    const auto second =
        purify::purify(image, profile_of(recognition::InputClass::kP), default_options());
    REQUIRE(first.ok());
    REQUIRE(second.ok());
    REQUIRE(first.value().pages.size() == second.value().pages.size());
    for (std::size_t index = 0; index < first.value().pages.size(); ++index) {
        const auto& a = first.value().pages[index];
        const auto& b = second.value().pages[index];
        CHECK(a.image.pixels == b.image.pixels);
        CHECK(a.image.width == b.image.width);
        CHECK(a.image.height == b.image.height);
        CHECK(a.content.x == b.content.x);
        CHECK(a.content.y == b.content.y);
        CHECK(a.content.width == b.content.width);
        CHECK(a.content.height == b.content.height);
        CHECK(a.mask.bits == b.mask.bits);
        CHECK(a.seams == b.seams);
        CHECK(a.source_id == b.source_id);
    }
}

TEST_CASE("purify P: 旋转扩边后仍收敛到 max_side_px（kletka 回归）", "[purify][api]") {
    // 大图 + 1 度倾斜：deskew 旋转外接框会超过 max_side_px，必须再收敛一次。
    const auto page = make_music_page(2000, 1000);
    const auto tilted = rotate_copy(page, 1.0);
    auto options = default_options();
    options.max_side_px = 1200;
    const auto first =
        purify::purify(tilted, profile_of(recognition::InputClass::kP), options);
    REQUIRE(first.ok());
    const auto& out = first.value().pages.front();
    CHECK(std::max(out.image.width, out.image.height) <= 1200);
    CHECK(out.mask.width == out.image.width);
    CHECK(out.mask.height == out.image.height);
    CHECK(out.content.width > 0);
    CHECK(out.content.height > 0);
    CHECK(out.content.x >= 0);
    CHECK(out.content.y >= 0);
    CHECK(out.content.x1() <= out.image.width);
    CHECK(out.content.y1() <= out.image.height);

    // 同输入两跑确定性。
    const auto second =
        purify::purify(tilted, profile_of(recognition::InputClass::kP), options);
    REQUIRE(second.ok());
    const auto& out_second = second.value().pages.front();
    CHECK(out.image.width == out_second.image.width);
    CHECK(out.image.height == out_second.image.height);
    CHECK(out.image.pixels == out_second.image.pixels);
    CHECK(out.content.x == out_second.content.x);
    CHECK(out.content.y == out_second.content.y);
    CHECK(out.content.width == out_second.content.width);
    CHECK(out.content.height == out_second.content.height);
    CHECK(out.mask.bits == out_second.mask.bits);

    // 关掉 deskew 时画布不会被旋转放大：像素不同，证明用例确实覆盖了旋转路径。
    auto no_deskew = options;
    no_deskew.enable_deskew = false;
    const auto plain =
        purify::purify(tilted, profile_of(recognition::InputClass::kP), no_deskew);
    REQUIRE(plain.ok());
    CHECK(plain.value().pages.front().image.pixels != out.image.pixels);
    CHECK(std::max(plain.value().pages.front().image.width,
                   plain.value().pages.front().image.height) <= 1200);
}

TEST_CASE("purify P: 空图/坏图/空白页错误路径", "[purify][api]") {
    const common::Image empty;
    const auto empty_result =
        purify::purify(empty, profile_of(recognition::InputClass::kP), default_options());
    REQUIRE_FALSE(empty_result.ok());
    CHECK(empty_result.error().code == common::ErrorCode::kImageInvalid);

    auto broken = make_music_page(200, 150);
    broken.pixels.resize(10);
    const auto broken_result =
        purify::purify(broken, profile_of(recognition::InputClass::kP), default_options());
    REQUIRE_FALSE(broken_result.ok());
    CHECK(broken_result.error().code == common::ErrorCode::kImageInvalid);

    const auto blank = make_rgb(240, 180);
    const auto blank_result =
        purify::purify(blank, profile_of(recognition::InputClass::kP), default_options());
    REQUIRE_FALSE(blank_result.ok());
    CHECK(blank_result.error().code == common::ErrorCode::kPurifyFailed);

    const std::vector<common::Image> no_frames;
    const auto no_frames_result = purify::purify(
        std::span<const common::Image>(no_frames.data(), 0),
        profile_of(recognition::InputClass::kP), default_options());
    REQUIRE_FALSE(no_frames_result.ok());
    CHECK(no_frames_result.error().code == common::ErrorCode::kImageInvalid);
}

TEST_CASE("purify P: ±2 度倾斜被校正，>max 记 deskew_skipped", "[purify][api]") {
    const auto page = make_music_page(800, 600);
    const auto tilted = rotate_copy(page, 2.0);
    const auto corrected =
        purify::purify(tilted, profile_of(recognition::InputClass::kP), default_options());
    REQUIRE(corrected.ok());
    const auto& corrected_page = corrected.value().pages.front();
    // 旋转后外接框应大于原图；content 仍在页内。
    CHECK(corrected_page.image.width >= tilted.width);
    CHECK(corrected_page.image.height >= tilted.height);
    CHECK(corrected_page.content.x1() <= corrected_page.image.width);
    CHECK(corrected_page.content.y1() <= corrected_page.image.height);
    const auto residual = aiaomr::purify::detail::estimate_skew_deg(corrected_page.image, 5.0);
    REQUIRE(residual.ok());
    CHECK(std::fabs(residual.value()) <= 0.4);

    // 8 度超过 max_deskew_deg=5：不转，记 warning。
    const auto strongly_tilted = rotate_copy(page, 8.0);
    const auto skipped =
        purify::purify(strongly_tilted, profile_of(recognition::InputClass::kP),
                       default_options());
    REQUIRE(skipped.ok());
    CHECK(has_warning(skipped.value(), "deskew_skipped"));
    CHECK(skipped.value().pages.front().image.width == strongly_tilted.width);
    CHECK(skipped.value().pages.front().image.height == strongly_tilted.height);
}

TEST_CASE("purify P: enable_deskew 关闭时不旋转", "[purify][api]") {
    auto options = default_options();
    options.enable_deskew = false;
    const auto page = make_music_page(500, 400);
    const auto tilted = rotate_copy(page, 2.0);
    const auto result =
        purify::purify(tilted, profile_of(recognition::InputClass::kP), options);
    REQUIRE(result.ok());
    CHECK_FALSE(has_warning(result.value(), "deskew_skipped"));
    CHECK(result.value().pages.front().image.width == tilted.width);
    CHECK(result.value().pages.front().image.height == tilted.height);
}

TEST_CASE("purify P: enable_denoise 影响输出像素", "[purify][api]") {
    auto image = make_music_page(400, 300);
    fill_rect(image, common::Rect{30, 20, 1, 1}, 0, 0, 0);   // 白边上的孤立噪点
    auto denoise_on = default_options();
    denoise_on.enable_denoise = true;
    auto denoise_off = default_options();
    denoise_off.enable_denoise = false;
    const auto with_denoise =
        purify::purify(image, profile_of(recognition::InputClass::kP), denoise_on);
    const auto without_denoise =
        purify::purify(image, profile_of(recognition::InputClass::kP), denoise_off);
    REQUIRE(with_denoise.ok());
    REQUIRE(without_denoise.ok());
    CHECK(with_denoise.value().pages.front().image.pixels !=
          without_denoise.value().pages.front().image.pixels);
}
