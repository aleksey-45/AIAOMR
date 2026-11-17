#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

#include "../synthetic.hpp"

// 手动性能检查（默认不跑）：ctest 过滤掉 [.]，用 --tags "[.perf]" 显式运行。
// 目标：assessment 最大 P 页 14468x4960 单页 <=2s（M1 取舍见 purify_spec §9）。

using namespace aiaomr::purify::test;
namespace common = aiaomr::common;
namespace purity = aiaomr::purify;
namespace recognition = aiaomr::recognition;

TEST_CASE("perf: P 单页 14468x4960 <=2s", "[.][perf]") {
    constexpr int kWidth = 14468;
    constexpr int kHeight = 4960;
    auto image = make_rgb(kWidth, kHeight);
    // 稀疏乐谱：每 40 行一条横线，避免 71MP 全图噪声。
    for (int y = 100; y < kHeight - 100; y += 40) {
        fill_rect(image, common::Rect{200, y, kWidth - 400, 3}, 30, 30, 30);
    }
    for (int x = 200; x < kWidth - 200; x += 600) {
        fill_rect(image, common::Rect{x, 100, 3, kHeight - 200}, 30, 30, 30);
    }
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    purity::PurifyOptions options;
    options.max_side_px = 4096;
    const auto result = purity::purify(image, profile, options);
    REQUIRE(result.ok());
    const auto& page = result.value().pages.front();
    INFO("duration_ms=" << result.value().report.duration_ms
                        << " page=" << page.image.width << "x" << page.image.height
                        << " content=" << page.content.x << "," << page.content.y << ","
                        << page.content.width << "x" << page.content.height);
    CHECK(std::max(page.image.width, page.image.height) <= 4096);
    CHECK(result.value().report.duration_ms <= 2000.0);
}
