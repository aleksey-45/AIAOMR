#include "catch_amalgamated.hpp"

#include <optional>

#include "aiaomr/common/api.hpp"

#include "../../stitch/system/internal.hpp"
#include "system_merge_fixture.hpp"

// 号行补回前的线网格对齐：上下两帧同一条系统各自只检出 5 线的一部分、且缺的线不是
// 同一根时，必须按线内容对齐而不是按数组下标对减（后者会得到一个线距的错位，补回条
// 里就会带上上一帧的谱线，页顶出现重复线）。

using aiaomr::purify::detail::align_band_shift;
using aiaomr::purify::detail::SystemBand;
using namespace aiaomr::purify::test::system_merge;

TEST_CASE("prepend align: 两帧缺的线不同也按线内容对齐", "[purify][system][prepend]") {
    const Image canvas = make_page_canvas();
    constexpr int kShift = 20;
    const Image upper = crop_rows(canvas, 0, 500);
    const Image lower = crop_rows(canvas, kShift, 500);
    auto upper_bands = extract_bands(upper);
    auto lower_bands = extract_bands(lower);
    REQUIRE(upper_bands.ok);
    REQUIRE(lower_bands.ok);
    REQUIRE_FALSE(upper_bands.bands.empty());
    REQUIRE_FALSE(lower_bands.bands.empty());

    SystemBand upper_band = upper_bands.bands.front();
    SystemBand lower_band = lower_bands.bands.front();
    REQUIRE(upper_band.first_line_centers.size() >= 3);
    REQUIRE(lower_band.first_line_centers.size() >= 3);
    // 上帧漏最上面一根线、下帧漏最下面一根线：下标对减会得到 kShift+kStaffSpacing。
    upper_band.first_line_centers.erase(upper_band.first_line_centers.begin());
    lower_band.first_line_centers.pop_back();

    const std::optional<int> shift = align_band_shift(upper, lower, upper_band, lower_band);
    REQUIRE(shift.has_value());
    CHECK(*shift == kShift);
}

TEST_CASE("prepend align: 两帧内容无关时不给偏移", "[purify][system][prepend]") {
    Image upper = blank_page(600, 300);
    Image lower = blank_page(600, 300);
    for (int y = 30; y < 90; ++y) {
        paint_dark(upper, 0, y, 200, 1);
        paint_dark(lower, 400, y, 200, 1);
    }
    SystemBand band;
    band.first_line_centers = {40, 53, 66, 79, 92};
    band.staff_lines = 5;
    CHECK_FALSE(align_band_shift(upper, lower, band, band).has_value());
}
