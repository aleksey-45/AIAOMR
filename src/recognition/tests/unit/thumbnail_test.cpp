#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/thumbnail.hpp"
#include "../test_helpers.hpp"

namespace {

using aiaomr::recognition::internal::downscale_to_jpeg;
using aiaomr::recognition::internal::thumbnail_version;

constexpr int kMaxSide = 1600;
constexpr int kMaxPixels = 1200000;
constexpr int kMinSide = 800;
constexpr int kJpegQuality = 88;

}  // namespace

TEST_CASE("thumbnail does not upscale small images", "[recognition][thumbnail]") {
    const auto image = aiaomr::test::make_test_image(320, 200, 1);
    auto thumbnail = downscale_to_jpeg(image, kMaxSide, kMaxPixels, kMinSide, kJpegQuality);
    REQUIRE(thumbnail.ok());
    REQUIRE(thumbnail.value().width == 320);
    REQUIRE(thumbnail.value().height == 200);
    REQUIRE_FALSE(thumbnail.value().jpeg.empty());
    REQUIRE(thumbnail.value().jpeg[0] == 0xFF);
    REQUIRE(thumbnail.value().jpeg[1] == 0xD8);
    REQUIRE(thumbnail.value().low_resolution);
}

TEST_CASE("thumbnail respects max side and max pixels", "[recognition][thumbnail]") {
    const auto image = aiaomr::test::make_test_image(2400, 1600, 2);
    auto thumbnail = downscale_to_jpeg(image, kMaxSide, kMaxPixels, kMinSide, kJpegQuality);
    REQUIRE(thumbnail.ok());
    const int width = thumbnail.value().width;
    const int height = thumbnail.value().height;
    REQUIRE(width <= kMaxSide);
    REQUIRE(height <= kMaxSide);
    REQUIRE(std::max(width, height) <= kMaxSide);
    REQUIRE(static_cast<long long>(width) * height <= kMaxPixels);
    REQUIRE(width > 0);
    REQUIRE(height > 0);
    REQUIRE_FALSE(thumbnail.value().low_resolution);

    // 长边裁剪优先于像素预算时也不能超过像素上限。
    const auto wide = aiaomr::test::make_test_image(4000, 400, 3);
    auto wide_thumb = downscale_to_jpeg(wide, kMaxSide, kMaxPixels, kMinSide, kJpegQuality);
    REQUIRE(wide_thumb.ok());
    REQUIRE(wide_thumb.value().width <= kMaxSide);
    REQUIRE(wide_thumb.value().height <= kMaxSide);
    REQUIRE(static_cast<long long>(wide_thumb.value().width) * wide_thumb.value().height <=
            kMaxPixels);
}

TEST_CASE("thumbnail encoding is deterministic", "[recognition][thumbnail]") {
    const auto image = aiaomr::test::make_test_image(900, 600, 4);
    auto first = downscale_to_jpeg(image, kMaxSide, kMaxPixels, kMinSide, kJpegQuality);
    auto second = downscale_to_jpeg(image, kMaxSide, kMaxPixels, kMinSide, kJpegQuality);
    REQUIRE(first.ok());
    REQUIRE(second.ok());
    REQUIRE(first.value().width == second.value().width);
    REQUIRE(first.value().height == second.value().height);
    REQUIRE(first.value().jpeg == second.value().jpeg);
}

TEST_CASE("thumbnail supports grayscale input and rejects invalid images",
          "[recognition][thumbnail]") {
    const auto gray = aiaomr::test::make_gray_image(640, 480, 200);
    auto thumbnail = downscale_to_jpeg(gray, kMaxSide, kMaxPixels, kMinSide, kJpegQuality);
    REQUIRE(thumbnail.ok());
    REQUIRE(thumbnail.value().width == 640);
    REQUIRE(thumbnail.value().height == 480);

    aiaomr::common::Image empty;
    auto invalid = downscale_to_jpeg(empty, kMaxSide, kMaxPixels, kMinSide, kJpegQuality);
    REQUIRE_FALSE(invalid.ok());
    REQUIRE(invalid.error().code == aiaomr::common::ErrorCode::kImageInvalid);
}

TEST_CASE("thumbnail version changes with encoding parameters", "[recognition][thumbnail]") {
    aiaomr::recognition::RecognizeOptions options;
    const std::string baseline = thumbnail_version(options);
    REQUIRE(baseline.find("thumbnail-v1") != std::string::npos);

    options.max_pixels = 800000;
    REQUIRE(thumbnail_version(options) != baseline);

    options.max_pixels = 1200000;
    options.jpeg_quality = 80;
    REQUIRE(thumbnail_version(options) != baseline);
}
