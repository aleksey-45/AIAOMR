#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../stitch/system_internal.hpp"
#include "../../system/detect.hpp"
#include "aiaomr/common/api.hpp"

namespace {

using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::SystemDetectParams;
using aiaomr::purify::detail::detect_system_bands;
using aiaomr::purify::detail::detect_system_bands_by_spacing;

GrayImage blank(int width, int height) {
    GrayImage gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return gray;
}

void paint_line(GrayImage& gray, int y) {
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = 0; x < gray.width; ++x) {
        gray.pixels[gray.index(x, y)] = 0;
    }
}

void paint_line_span(GrayImage& gray, int y, int x0, int x1) {
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = std::max(0, x0); x < std::min(gray.width, x1); ++x) {
        gray.pixels[gray.index(x, y)] = 0;
    }
}

}  // namespace

TEST_CASE("system detect: 五线 + TAB 配成一条系统", "[purify][system]") {
    GrayImage gray = blank(400, 300);
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, 60 + line * 20);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(gray, 180 + line * 25);
    }
    const auto bands = detect_system_bands(gray, SystemDetectParams{});
    REQUIRE(bands.size() == 1);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].tab_lines == 4);
    // 上边 = 首线 - max(12, 2.5%×300=8) → 48；下边 = 末线 + max(8, 2%×300=6) → 263。
    CHECK(bands[0].y0 == 48);
    CHECK(bands[0].y1 == 263);
    CHECK(bands[0].first_line == 60);
}

TEST_CASE("system detect: 帧底只剩两根 TAB 弦的残带标为底部切残", "[purify][system]") {
    // 页底把 TAB 块切掉一半：band 贴底且 tab_lines=2，跨帧去重要靠 clip_edge 认出来。
    aiaomr::common::Image image;
    image.width = 400;
    image.height = 228;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    const auto paint_dark_line = [&image](int y) {
        for (int x = 0; x < image.width; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = pixel[1] = pixel[2] = 0;
        }
    };
    for (int line = 0; line < 5; ++line) {
        paint_dark_line(60 + line * 20);
    }
    paint_dark_line(190);
    paint_dark_line(220);
    const auto frame = aiaomr::purify::detail::extract_bands_structured(image);
    REQUIRE(frame.bands.size() == 1);
    CHECK(frame.bands[0].staff_lines == 5);
    CHECK(frame.bands[0].tab_lines == 2);
    CHECK(frame.bands[0].clip_edge == aiaomr::purify::detail::ClipEdge::kBottom);
}

TEST_CASE("system detect: 无长横线时为空", "[purify][system]") {
    const GrayImage gray = blank(200, 120);
    CHECK(detect_system_bands(gray, SystemDetectParams{}).empty());
}

TEST_CASE("system detect: 参数可收紧线行判据", "[purify][system]") {
    GrayImage gray = blank(400, 300);
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, 60 + line * 20);
    }
    // 线只画 70% 宽度：默认 60% 判据仍成立，90% 判据就不成立。
    for (int line = 0; line < 5; ++line) {
        for (int x = 280; x < 400; ++x) {
            gray.pixels[gray.index(x, 60 + line * 20)] = 255;
        }
    }
    CHECK(detect_system_bands(gray, SystemDetectParams{}).size() == 1);
    SystemDetectParams strict;
    strict.line_pixel_fraction = 0.90;
    CHECK(detect_system_bands(gray, strict).empty());
}

TEST_CASE("system detect: 半宽梁/符头行不并进线中心", "[purify][system]") {
    // 视频高亮帧里密集的梁只覆盖半个页面宽度：行暗比例 ~0.5，高于 0.35 的线行判据
    // 却低于 0.6。若把它们当线，5 线 staff 的中心间距被打乱，块被当成 non-staff 丢弃
    // （da_shi 95-96 小节整行消失）。
    GrayImage gray = blank(400, 400);
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, 60 + line * 20);
    }
    for (const int top : {66, 86, 106, 126}) {
        for (int y = top; y < top + 4; ++y) {
            for (int x = 0; x < 200; ++x) {
                gray.pixels[gray.index(x, y)] = 0;
            }
        }
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(gray, 220 + line * 30); // TAB 弦距 1.5×staff 线距
    }
    const auto bands = detect_system_bands_by_spacing(gray, SystemDetectParams{});
    REQUIRE(bands.size() == 1);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].tab_lines == 4);
}

TEST_CASE("system detect: 半页宽的末行系统仍成带", "[purify][system]") {
    // 全页宽系统只覆盖上半页，末行只有 43% 宽：固定 0.6 的线行比例会把它整行丢掉。
    // 末行里的横梁比谱线更短，残区相对阈值不能把梁行也算成线。
    GrayImage gray = blank(1000, 900);
    for (int line = 0; line < 5; ++line) {
        paint_line(gray, 60 + line * 20);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(gray, 220 + line * 30);
    }
    for (int line = 0; line < 5; ++line) {
        paint_line_span(gray, 560 + line * 17, 0, 430);
    }
    for (const int top : {577, 594}) {
        for (int y = top; y < top + 4; ++y) {
            paint_line_span(gray, y, 0, 300); // 梁比末行谱线短
        }
    }
    for (int line = 0; line < 4; ++line) {
        paint_line_span(gray, 700 + line * 25, 0, 430);
    }
    const auto bands = detect_system_bands_by_spacing(gray, SystemDetectParams{});
    REQUIRE(bands.size() == 2);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].tab_lines == 4);
    CHECK(bands[1].staff_lines == 5);
    CHECK(bands[1].tab_lines == 4);
    CHECK(bands[1].y0 > 500);
}

TEST_CASE("system detect: 长拼接页上自适应线距把 staff/TAB 分开", "[purify][system]") {
    // 400x3100：4 组 staff(5 线,13px)+TAB(4 线,20px)；staff→TAB 60、系统间 190。
    GrayImage gray = blank(400, 3100);
    for (int system = 0; system < 4; ++system) {
        const int base = 60 + system * 362;
        for (int line = 0; line < 5; ++line) {
            paint_line(gray, base + line * 13);
        }
        for (int line = 0; line < 4; ++line) {
            paint_line(gray, base + 112 + line * 20);
        }
    }
    // 旧比例阈值（4%×3100=124、12%×3100=372）会把 staff/TAB 与相邻系统并块，
    // 这是 P2 在净化拼接页上系统数只有基线一半的失败模式。
    const auto legacy = detect_system_bands(gray, SystemDetectParams{});
    CHECK(legacy.size() < 4);
    // 结构判定路径按 s=13 分组（块 gap=2.2s=29），再按块内线距比例分 staff/TAB，
    // 得到 4 条 staff:5+tab:4 的带。
    const auto adaptive = detect_system_bands_by_spacing(gray, SystemDetectParams{});
    REQUIRE(adaptive.size() == 4);
    for (const auto& band : adaptive) {
        CHECK(band.staff_lines == 5);
        CHECK(band.tab_lines == 4);
    }
}

TEST_CASE("system detect: 结构判定处理紧邻系统、缺弦 TAB 与 TAB-only 页", "[purify][system]") {
    // 紧邻系统：3 条，staff 线距 15 / TAB 弦距 22 / staff→TAB 67，系统间隔只有 45 px。
    GrayImage tight = blank(400, 760);
    for (int system = 0; system < 3; ++system) {
        const int base = 60 + system * 238;
        for (int line = 0; line < 5; ++line) {
            paint_line(tight, base + line * 15);
        }
        for (int line = 0; line < 4; ++line) {
            paint_line(tight, base + 127 + line * 22);
        }
    }
    const auto tight_bands = detect_system_bands_by_spacing(tight, SystemDetectParams{});
    REQUIRE(tight_bands.size() == 3);
    for (const auto& band : tight_bands) {
        CHECK(band.staff_lines == 5);
        CHECK(band.tab_lines == 4);
    }

    // 缺一根 TAB 弦：2.2s 分组会切成 2+1，结构判定要拼回 3 线的同一块 TAB。
    GrayImage missing = blank(400, 400);
    for (int line = 0; line < 5; ++line) {
        paint_line(missing, 60 + line * 13);
    }
    paint_line(missing, 172);
    paint_line(missing, 192);
    paint_line(missing, 232);
    const auto missing_bands = detect_system_bands_by_spacing(missing, SystemDetectParams{});
    REQUIRE(missing_bands.size() == 1);
    CHECK(missing_bands[0].staff_lines == 5);
    CHECK(missing_bands[0].tab_lines == 3);

    // TAB-only 页：4 根等距线应落到 tab 槽（staff_lines=0），推断路径据此给 rows=[kTab]。
    GrayImage tab_only = blank(400, 300);
    for (int line = 0; line < 4; ++line) {
        paint_line(tab_only, 60 + line * 25);
    }
    const auto tab_bands = detect_system_bands_by_spacing(tab_only, SystemDetectParams{});
    REQUIRE(tab_bands.size() == 1);
    CHECK(tab_bands[0].staff_lines == 0);
    CHECK(tab_bands[0].tab_lines == 4);
}

TEST_CASE("median_spacing: 线距中位数覆盖不足两根与奇偶 gap", "[purify][system]") {
    using aiaomr::purify::detail::median_spacing;
    const std::vector<int> empty;
    const std::vector<int> one{60};
    CHECK(median_spacing(empty) == 0.0);
    CHECK(median_spacing(one) == 0.0);
    CHECK(median_spacing(std::vector<int>{60, 80}) == 20.0);
    CHECK(median_spacing(std::vector<int>{60, 80, 100}) == 20.0);
    // 偶数个 gap 取中间两数均值：gaps {10,20,30,40} → 25。
    CHECK(median_spacing(std::vector<int>{100, 110, 130, 160, 200}) == 25.0);
}
