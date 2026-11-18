#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../synthetic.hpp"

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

purify::PurifyOptions options_with(int max_side_px) {
    purify::PurifyOptions options;
    options.max_side_px = max_side_px;
    return options;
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

TEST_CASE("purify V: 两帧拼成一页并保留接缝", "[purify][api][v]") {
    const auto page = make_tall_page(300, 400);
    std::vector<common::Image> frames;
    frames.push_back(crop_copy(page, common::Rect{0, 0, 300, 260}));
    frames.push_back(crop_copy(page, common::Rect{0, 180, 300, 220}));
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options_with(4096));
    REQUIRE(result.ok());
    const auto& set = result.value();
    CHECK(set.report.cls == purify::PurifyClass::kV);
    CHECK(set.report.input_frames == 2);
    CHECK(set.report.dropped_frames == 0);
    CHECK(set.report.output_pages == 1);
    REQUIRE(set.pages.size() == 1);
    const auto& stitched = set.pages.front();
    CHECK(std::abs(stitched.image.height - 400) <= 4);
    CHECK(stitched.image.width == 300);
    REQUIRE(stitched.seams.size() == 1);
    CHECK(stitched.mask.width == stitched.image.width);
    CHECK(stitched.mask.height == stitched.image.height);
    CHECK(stitched.source_id.find("frame_") != std::string::npos);
    // 接缝不切墨迹：接缝行没有横线。
    const std::size_t seam_dark =
        count_dark_pixels(stitched.image, common::Rect{0, stitched.seams.front(), 300, 1});
    CHECK(seam_dark <= 20);
}

TEST_CASE("purify V: 上下颠倒的帧输入被重排后正常拼接", "[purify][api][v]") {
    const auto page = make_tall_page(300, 400);
    std::vector<common::Image> frames;
    frames.push_back(crop_copy(page, common::Rect{0, 180, 300, 220}));   // 下帧先出现
    frames.push_back(crop_copy(page, common::Rect{0, 0, 300, 260}));
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options_with(4096));
    REQUIRE(result.ok());
    REQUIRE(result.value().pages.size() == 1);
    CHECK(std::abs(result.value().pages.front().image.height - 400) <= 4);
}

TEST_CASE("purify V: 重复帧去重", "[purify][api][v]") {
    const auto page = make_tall_page(300, 400);
    const auto frame = crop_copy(page, common::Rect{0, 0, 300, 260});
    std::vector<common::Image> frames{frame, frame};
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options_with(4096));
    REQUIRE(result.ok());
    CHECK(result.value().report.dropped_frames == 1);
    CHECK(result.value().report.output_pages == 1);
    CHECK(result.value().pages.size() == 1);
}

TEST_CASE("purify V: 重叠不足输出多页并记 low_overlap", "[purify][api][v]") {
    const auto page = make_tall_page(300, 700);
    std::vector<common::Image> frames;
    frames.push_back(crop_copy(page, common::Rect{0, 0, 300, 150}));
    frames.push_back(crop_copy(page, common::Rect{0, 550, 300, 150}));
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options_with(4096));
    REQUIRE(result.ok());
    CHECK(result.value().pages.size() == 2);
    CHECK(has_warning(result.value(), "low_overlap"));
}

TEST_CASE("purify V: UI 掩码随拼接页输出且不覆盖乐谱", "[purify][api][v]") {
    const auto page = make_tall_page(300, 400);
    auto top = crop_copy(page, common::Rect{0, 0, 300, 260});
    fill_rect(top, common::Rect{0, 0, 300, 20}, 0, 0, 0);   // 顶部播放器条
    std::vector<common::Image> frames{top, crop_copy(page, common::Rect{0, 180, 300, 220})};
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options_with(4096));
    REQUIRE(result.ok());
    REQUIRE(result.value().pages.size() == 1);
    const auto& page_out = result.value().pages.front();
    CHECK(page_out.mask.at(150, 5) == 255);
    CHECK(page_out.mask.at(150, 200) == 0);
    CHECK(page_out.mask.bits.size() ==
          static_cast<std::size_t>(page_out.image.width) * page_out.image.height);
}

TEST_CASE("purify S: 长图去滚动条后拼成一页", "[purify][api][s]") {
    auto image = make_tall_page(300, 900);
    fill_rect(image, common::Rect{292, 0, 8, 900}, 180, 180, 180);   // 滚动条
    const auto result =
        purify::purify(image, profile_of(recognition::InputClass::kS), options_with(4096));
    REQUIRE(result.ok());
    const auto& set = result.value();
    CHECK(set.report.cls == purify::PurifyClass::kS);
    REQUIRE(set.pages.size() == 1);
    const auto& page = set.pages.front();
    CHECK(page.image.width <= 292);
    CHECK(page.image.height == 900);
    CHECK(page.mask.width == page.image.width);
    CHECK(page.mask.height == page.image.height);
    CHECK(page.content.x1() <= page.image.width);
}

TEST_CASE("purify S: 超过 max_side 的窗口切段后仍输出合法页面", "[purify][api][s]") {
    const auto image = make_tall_page(300, 1600);
    const auto result =
        purify::purify(image, profile_of(recognition::InputClass::kS), options_with(600));
    REQUIRE(result.ok());
    REQUIRE(result.value().pages.size() == 1);
    const auto& page = result.value().pages.front();
    CHECK(std::max(page.image.width, page.image.height) == 600);
    // 300:1600 的长宽比应保持。
    const double aspect = static_cast<double>(page.image.width) / page.image.height;
    CHECK(std::fabs(aspect - 300.0 / 1600.0) <= 0.01);
    CHECK(has_warning(result.value(), "seam_no_gap") == false);
}

TEST_CASE("purify S: 空白长图降级为整页 + warning", "[purify][api][s]") {
    const auto blank = make_rgb(280, 800);
    const auto result =
        purify::purify(blank, profile_of(recognition::InputClass::kS), options_with(4096));
    REQUIRE(result.ok());
    REQUIRE(result.value().pages.size() == 1);
    CHECK(has_warning(result.value(), "content_not_found"));
}

TEST_CASE("purify V: 系统带拼接去重后输出一页", "[purify][api][v]") {
    const auto page = make_tall_page(300, 500);
    std::vector<common::Image> frames{crop_copy(page, common::Rect{0, 0, 300, 320}),
                                      crop_copy(page, common::Rect{0, 180, 300, 320})};
    auto options = options_with(4096);
    options.system_stitch = true;
    options.clean_video_ui = true;
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options);
    REQUIRE(result.ok());
    CHECK(has_warning(result.value(), "system_stitch_failed") == false);
    REQUIRE(result.value().pages.size() >= 1);
    CHECK(result.value().pages.front().image.height <= 640);
}

TEST_CASE("purify V: 全部帧非法返回 kImageInvalid", "[purify][api][v]") {
    std::vector<common::Image> frames{common::Image{}, common::Image{}};
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options_with(4096));
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kImageInvalid);
}

TEST_CASE("purify V: 非法帧被跳过并记 frame_invalid", "[purify][api][v]") {
    const auto page = make_tall_page(300, 400);
    std::vector<common::Image> frames{common::Image{}, crop_copy(page, common::Rect{0, 0, 300, 300})};
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options_with(4096));
    REQUIRE(result.ok());
    CHECK(has_warning(result.value(), "frame_invalid"));
    CHECK(result.value().report.dropped_frames == 1);
    CHECK(result.value().pages.size() == 1);
}

TEST_CASE("purify V: UI 覆盖过高记 mask_high_coverage", "[purify][api][v]") {
    auto image = make_tall_page(300, 400);
    fill_rect(image, common::Rect{0, 0, 300, 200}, 20, 20, 20);   // 上半屏固定 UI
    std::vector<common::Image> frames{image};
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options_with(4096));
    REQUIRE(result.ok());
    CHECK(has_warning(result.value(), "mask_high_coverage"));
}

TEST_CASE("purify V: max_pages 截断并记 max_pages_exceeded", "[purify][api][v]") {
    const auto page = make_tall_page(300, 900);
    std::vector<common::Image> frames{crop_copy(page, common::Rect{0, 0, 300, 150}),
                                      crop_copy(page, common::Rect{0, 350, 300, 150}),
                                      crop_copy(page, common::Rect{0, 700, 300, 150})};
    auto options = options_with(4096);
    options.max_pages = 1;
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options);
    REQUIRE(result.ok());
    CHECK(result.value().pages.size() == 1);
    CHECK(has_warning(result.value(), "max_pages_exceeded"));
}

TEST_CASE("purify V: 黄色高亮/青蓝播放线/蓝色进度条被颜色抑制", "[purify][api][v]") {
    common::Image frame = make_rgb(400, 260);
    draw_music(frame, 40, 30, 320, 170, 12);
    // 黄色当前小节高亮（覆盖乐谱区，模拟视频半透明叠加）
    fill_rect(frame, common::Rect{200, 30, 80, 170}, 250, 246, 210);
    // 青色播放头竖线（跨五线/TAB 带）
    fill_rect(frame, common::Rect{240, 30, 2, 170}, 180, 235, 235);
    // 蓝色进度条（底部）
    fill_rect(frame, common::Rect{0, 228, 400, 22}, 30, 90, 200);

    std::vector<common::Image> frames{frame};
    purify::PurifyOptions options = options_with(4096);
    options.clean_video_ui = true;
    options.suppress_color_ui = true;
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options);
    REQUIRE(result.ok());
    REQUIRE_FALSE(result.value().pages.empty());
    const common::Image& page = result.value().pages.front().image;
    int colored = 0;
    int dark = 0;
    for (int y = 0; y < page.height; ++y) {
        const uint8_t* row = page.row(y);
        for (int x = 0; x < page.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * page.channels;
            const int r = pixel[0];
            const int g = pixel[1];
            const int b = pixel[2];
            if ((r - b > 16 && g - b > 12 && r > 170 && g > 170) ||
                (b - r > 16 && g - r > 14 && b > 150 && g > 150) ||
                (b - r > 55 && b > 80 && r < 140)) {
                ++colored;
            }
            if (r < 90 && g < 90 && b < 90) {
                ++dark;
            }
        }
    }
    CHECK(colored == 0);      // UI 叠色已全部抹白
    CHECK(dark > 200);        // 谱面黑线/音符仍在
}

TEST_CASE("purify V: suppress_color_ui=false 时保留叠色（行为开关）", "[purify][api][v]") {
    common::Image frame = make_rgb(240, 160);
    draw_music(frame, 20, 20, 200, 100, 12);
    fill_rect(frame, common::Rect{120, 20, 60, 100}, 250, 246, 210);
    std::vector<common::Image> frames{frame};
    purify::PurifyOptions options = options_with(4096);
    options.clean_video_ui = true;
    options.suppress_color_ui = false;
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options);
    REQUIRE(result.ok());
    REQUIRE_FALSE(result.value().pages.empty());
    const common::Image& page = result.value().pages.front().image;
    int colored = 0;
    for (int y = 0; y < page.height; ++y) {
        const uint8_t* row = page.row(y);
        for (int x = 0; x < page.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * page.channels;
            if (pixel[0] - pixel[2] > 16 && pixel[1] - pixel[2] > 12) {
                ++colored;
            }
        }
    }
    CHECK(colored > 0);
}
TEST_CASE("purify V: 亮色彩线被抹白、暗色叠色保持不动（容错优先）", "[purify][api][v]") {
    common::Image frame = make_rgb(420, 240);
    draw_music(frame, 30, 30, 360, 150, 12);
    // 绿色播放头竖线（V 视频实测淡青绿）
    fill_rect(frame, common::Rect{220, 30, 3, 150}, 182, 194, 174);
    // 半透明黄色高亮压在黑色墨迹上 -> 深黄褐色；应去色保留为中性暗灰
    fill_rect(frame, common::Rect{300, 40, 45, 120}, 140, 140, 100);
    // 黄色高亮底（亮）
    fill_rect(frame, common::Rect{150, 30, 60, 150}, 247, 246, 214);

    std::vector<common::Image> frames{frame};
    purify::PurifyOptions options = options_with(4096);
    options.clean_video_ui = true;
    options.suppress_color_ui = true;
    const auto result = purify::purify(
        std::span<const common::Image>(frames.data(), frames.size()),
        profile_of(recognition::InputClass::kV), options);
    REQUIRE(result.ok());
    REQUIRE_FALSE(result.value().pages.empty());
    const common::Image& page = result.value().pages.front().image;
    int green = 0;
    int dark_colored = 0;
    int dark_neutral = 0;
    for (int y = 0; y < page.height; ++y) {
        const uint8_t* row = page.row(y);
        for (int x = 0; x < page.width; ++x) {
            const uint8_t* pixel = row + static_cast<std::size_t>(x) * page.channels;
            const int r = pixel[0];
            const int g = pixel[1];
            const int b = pixel[2];
            if (g - r >= 5 && g - b >= 10 && g > 150) {
                ++green;
            }
            const int chroma = std::max(r, std::max(g, b)) - std::min(r, std::min(g, b));
            if (chroma >= 12 && (r + g + b) / 3 < 150) {
                ++dark_colored;
            }
            if (chroma < 6 && (r + g + b) / 3 < 150) {
                ++dark_neutral;
            }
        }
    }
    CHECK(green == 0);          // 亮色播放线已抹白
    CHECK(dark_colored > 0);    // 暗色叠色（V<170）按容错优先保持不动
    CHECK(dark_neutral > 100);  // 谱面深色内容仍在
}