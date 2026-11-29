#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"

#include "../../video_flow.hpp"

namespace {

using aiaomr::common::Image;
using aiaomr::common::Rect;

Image white_page(int width, int height) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    return image;
}

void paint_band(Image& image, int top, int bottom) {
    for (int y = top; y < bottom; ++y) {
        for (int x = 0; x < image.width; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = pixel[1] = pixel[2] = 20;
        }
    }
}

void paint_lines(Image& image, int top, int spacing, int count) {
    for (int line = 0; line < count; ++line) {
        paint_band(image, top + line * spacing, top + line * spacing + 2);
    }
}

}  // namespace

TEST_CASE("music ROI: staff/TAB line groups trim title and player bars",
          "[purify][video][roi]") {
    Image image = white_page(800, 1000);
    paint_band(image, 20, 50);              // 标题/页眉
    paint_band(image, 930, 980);            // 底部播放器条
    paint_lines(image, 180, 20, 5);         // staff 5 线组
    paint_lines(image, 330, 14, 4);         // TAB 4 线组
    int spacing = 0;
    int outside_ink = 0;
    const Rect roi = aiaomr::purify::detail::detect_music_roi(image, &spacing, &outside_ink);
    REQUIRE_FALSE(roi.empty());
    CHECK(spacing >= 10);
    // ROI 覆盖两组线组，且裁掉标题（上方）与播放器条（下方）。
    CHECK(roi.y > 50);
    CHECK(roi.y1() < 930);
    CHECK(roi.height >= 220);
    CHECK(outside_ink > 0);
}

TEST_CASE("music ROI: fallback when no line groups or blank page",
          "[purify][video][roi]") {
    Image blank = white_page(400, 600);
    int spacing = 0;
    int outside_ink = 0;
    CHECK(aiaomr::purify::detail::detect_music_roi(blank, &spacing, &outside_ink).empty());

    Image only_title = white_page(400, 600);
    paint_band(only_title, 30, 70);
    CHECK(aiaomr::purify::detail::detect_music_roi(only_title, &spacing, &outside_ink).empty());
}
