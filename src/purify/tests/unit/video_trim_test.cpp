#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"

#include "../../video/internal.hpp"
#include "../../video_flow.hpp"

namespace {

using aiaomr::common::Image;
using aiaomr::common::Rect;

void set_pixel(Image& image, int x, int y, int r, int g, int b) {
    uint8_t* pixel = image.pixel(x, y);
    pixel[0] = static_cast<uint8_t>(r);
    pixel[1] = static_cast<uint8_t>(g);
    pixel[2] = static_cast<uint8_t>(b);
}

bool pixel_is(const Image& image, int x, int y, int r, int g, int b) {
    const uint8_t* pixel = image.pixel(x, y);
    return pixel[0] == r && pixel[1] == g && pixel[2] == b;
}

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

// 末行常只有 1-3 个小节，谱线不到页宽一半；ROI 仍要把它算进来。
void paint_short_lines(Image& image, int top, int spacing, int count, int width) {
    for (int line = 0; line < count; ++line) {
        for (int y = top + line * spacing; y < top + line * spacing + 2; ++y) {
            for (int x = 0; x < width; ++x) {
                uint8_t* pixel = image.pixel(x, y);
                pixel[0] = pixel[1] = pixel[2] = 20;
            }
        }
    }
}

} // namespace

TEST_CASE("music ROI: staff/TAB line groups trim title and player bars", "[purify][video][roi]") {
    Image image = white_page(800, 1000);
    paint_band(image, 20, 50);      // 标题/页眉
    paint_band(image, 930, 980);    // 底部播放器条
    paint_lines(image, 180, 20, 5); // staff 5 线组
    paint_lines(image, 330, 14, 4); // TAB 4 线组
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

TEST_CASE("tint wipe: pale highlight and dark playhead are removed, ink kept",
          "[purify][video][tint]") {
    Image image = white_page(3, 1);
    set_pixel(image, 0, 0, 255, 250, 240); // 半透明黄色小节高亮
    set_pixel(image, 1, 0, 33, 100, 212);  // 不透明蓝色播放头
    set_pixel(image, 2, 0, 30, 30, 30);    // 中性墨迹

    const int wiped = aiaomr::purify::detail::wipe_tint_overlays(image);
    CHECK(wiped == 2);
    CHECK(pixel_is(image, 0, 0, 255, 255, 255));
    CHECK(pixel_is(image, 1, 0, 255, 255, 255));
    CHECK(pixel_is(image, 2, 0, 30, 30, 30));
}

TEST_CASE("tint wipe: highlight over a staff line is desaturated, not whitened",
          "[purify][video][tint]") {
    Image image = white_page(2, 1);
    set_pixel(image, 0, 0, 150, 146, 138); // 黄色高亮下的灰谱线
    set_pixel(image, 1, 0, 220, 216, 208); // 黄色高亮下的浅灰谱线

    const int wiped = aiaomr::purify::detail::wipe_tint_overlays(image);
    CHECK(wiped == 2);
    CHECK(pixel_is(image, 0, 0, 150, 150, 150));
    CHECK(pixel_is(image, 1, 0, 220, 220, 220));
}

TEST_CASE("tint wipe: 整页低幅通道噪声不当作彩色高亮，真高亮/播放头仍处理",
          "[purify][video][tint][noise]") {
    // 噪声页（p25 通道差=12）改用 5×5 均值色判色：噪声纸面（chroma 12）保留，32×32 真高亮
    // （chroma 80）与 32×32 播放头（chroma 179）仍去掉。旧固定逐像素门=8 会把整页 16384
    // 像素都判成高亮。
    Image image = white_page(128, 128);
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 128; ++x) {
            set_pixel(image, x, y, 200, 188, 188); // 噪声纸面 chroma 12
        }
    }
    for (int y = 64; y < 96; ++y) {
        for (int x = 64; x < 96; ++x) {
            set_pixel(image, x, y, 250, 170, 170); // 真半透明高亮 chroma 80
        }
    }
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            set_pixel(image, x, y, 33, 100, 212); // 不透明彩色播放头 chroma 179
        }
    }
    const int wiped = aiaomr::purify::detail::wipe_tint_overlays(image);
    CHECK(wiped > 100);
    CHECK(pixel_is(image, 127, 127, 200, 188, 188));
    CHECK(pixel_is(image, 100, 10, 200, 188, 188));
    CHECK(pixel_is(image, 80, 80, 250, 250, 250));
    CHECK(pixel_is(image, 16, 16, 255, 255, 255));
}

TEST_CASE("music ROI: short final system narrower than half page is kept", "[purify][video][roi]") {
    Image image = white_page(800, 1000);
    paint_band(image, 20, 50);                 // 标题/页眉
    paint_band(image, 930, 980);               // 底部播放器条
    paint_lines(image, 180, 20, 5);            // 完整 staff 5 线组
    paint_lines(image, 330, 14, 4);            // 完整 TAB 4 线组
    paint_short_lines(image, 700, 20, 5, 320); // 末行 staff，仅 40% 页宽
    paint_short_lines(image, 820, 14, 4, 320); // 末行 TAB

    int spacing = 0;
    int outside_ink = 0;
    const Rect roi = aiaomr::purify::detail::detect_music_roi(image, &spacing, &outside_ink);
    REQUIRE_FALSE(roi.empty());
    CHECK(roi.y1() > 840);
    CHECK(outside_ink > 0);
}

TEST_CASE("music ROI: fallback when no line groups or blank page", "[purify][video][roi]") {
    Image blank = white_page(400, 600);
    int spacing = 0;
    int outside_ink = 0;
    CHECK(aiaomr::purify::detail::detect_music_roi(blank, &spacing, &outside_ink).empty());

    Image only_title = white_page(400, 600);
    paint_band(only_title, 30, 70);
    CHECK(aiaomr::purify::detail::detect_music_roi(only_title, &spacing, &outside_ink).empty());
}
