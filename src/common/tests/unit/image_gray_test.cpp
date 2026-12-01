#include "catch_amalgamated.hpp"

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"

using aiaomr::common::Image;

namespace {

Image make_rgb(int width, int height, uint8_t r, uint8_t g, uint8_t b) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = r;
            pixel[1] = g;
            pixel[2] = b;
        }
    }
    return image;
}

}  // namespace

TEST_CASE("gray_pixels: 统一口径就是 RGB 亮度 Y", "[common][image][gray]") {
    const Image red = make_rgb(2, 1, 255, 0, 0);
    std::vector<uint8_t> out(2, 0);
    aiaomr::common::gray_pixels(red, out.data());
    CHECK(out[0] == Catch::Approx(76).margin(1));

    const Image green = make_rgb(2, 1, 0, 255, 0);
    aiaomr::common::gray_pixels(green, out.data());
    CHECK(out[0] == Catch::Approx(150).margin(1));

    const Image gray = make_rgb(2, 1, 100, 100, 100);
    aiaomr::common::gray_pixels(gray, out.data());
    CHECK(out[0] == 100);
}

TEST_CASE("gray_pixels: 已是单通道时直接复制", "[common][image][gray]") {
    Image image;
    image.width = 2;
    image.height = 2;
    image.channels = 1;
    image.pixels = {1, 2, 3, 4};
    std::vector<uint8_t> out(4, 0);
    aiaomr::common::gray_pixels(image, out.data());
    CHECK(out == image.pixels);
}
