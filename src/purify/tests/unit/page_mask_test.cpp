#include "catch_amalgamated.hpp"

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

#include "../../p_flow.hpp"
#include "../../page_finalize.hpp"

namespace {

using aiaomr::common::Image;
using aiaomr::purify::Mask;
using aiaomr::purify::PurifiedPage;
using aiaomr::purify::PurifiedSet;
using aiaomr::purify::PurifyOptions;
using aiaomr::purify::PurifyWarning;
using aiaomr::purify::detail::append_clean_page;
using aiaomr::purify::detail::finalize_page;

// 白底 + 一块深灰墨：纯 0/255 二值会让 Otsu 阈值落到 0，被 find_content_box 当空白页拒绝，
// 所以墨色取 40（真实扫描也是灰阶墨迹）。
Image page_with_ink(int width, int height) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    for (int y = height / 3; y < height / 2; ++y) {
        for (int x = width / 4; x < width * 3 / 4; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = 40;
            pixel[1] = 40;
            pixel[2] = 40;
        }
    }
    return image;
}

// P 归一化要先在页内测到 staff 5 线组；纯色块页会按设计明确失败。
Image page_with_staff_lines(int width, int height) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3,
                        255);
    constexpr int kSpacing = 8;
    constexpr int kThickness = 2;
    for (int line = 0; line < 5; ++line) {
        for (int row = height / 3 + line * kSpacing;
             row < height / 3 + line * kSpacing + kThickness; ++row) {
            for (int x = width / 8; x < width * 7 / 8; ++x) {
                uint8_t* pixel = image.pixel(x, row);
                pixel[0] = 40;
                pixel[1] = 40;
                pixel[2] = 40;
            }
        }
    }
    return image;
}

Mask full_mask(int width, int height) {
    Mask mask;
    mask.width = width;
    mask.height = height;
    mask.bits.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return mask;
}

PurifyOptions options_for(bool keep_page_mask) {
    PurifyOptions options;
    options.enable_deskew = false;
    options.enable_denoise = false;
    options.page_max_side_px = 8192;
    options.keep_page_mask = keep_page_mask;
    return options;
}

} // namespace

TEST_CASE("页面级 mask：默认不保留", "[purify][mask]") {
    const Image image = page_with_ink(40, 30);
    std::vector<PurifyWarning> warnings;
    const PurifiedPage page =
        finalize_page(image, full_mask(40, 30), {}, {}, "page_001", options_for(false), warnings);
    // 收口按内容框裁掉白边：页面变小（40×30 的墨块只占中间），mask 默认丢弃。
    REQUIRE_FALSE(page.image.empty());
    CHECK(page.image.width < 40);
    CHECK(page.image.height < 30);
    CHECK(page.mask.empty());
}

TEST_CASE("页面级 mask：keep_page_mask 打开时保留并跟随缩放", "[purify][mask]") {
    const Image image = page_with_ink(40, 30);
    PurifyOptions options = options_for(true);
    options.page_max_side_px = 20; // 触发缩放，mask 必须跟着缩到同一尺寸
    std::vector<PurifyWarning> warnings;
    const PurifiedPage page =
        finalize_page(image, full_mask(40, 30), {}, {}, "page_001", options, warnings);
    REQUIRE_FALSE(page.mask.empty());
    CHECK(page.mask.width == page.image.width);
    CHECK(page.mask.height == page.image.height);
    CHECK(page.mask.at(0, 0) == 255);
}

TEST_CASE("P 流程不分配页面级 mask", "[purify][mask]") {
    for (const bool keep : {false, true}) {
        PurifiedSet set;
        const Image frame = page_with_staff_lines(400, 300);
        const auto appended = append_clean_page(set, frame, options_for(keep));
        INFO("append error: " << appended.error().message);
        REQUIRE(appended.ok());
        REQUIRE(set.pages.size() == 1);
        // P 的 mask 恒全 0（不做 UI 检测），即使 dump/review 要证据也没有信息可留。
        CHECK(set.pages.front().mask.empty());
    }
}
