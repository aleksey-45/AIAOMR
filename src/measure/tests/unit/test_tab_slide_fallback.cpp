// 滑线 Hough 的两视图兜底（真实 old_man_and_sea 基线裁片，CLI --dump 产出）：
//   - screenshot_070_q70 cell11 的 `/`、`\` 跨过贯穿整宽的 TAB 弦线；原视图一条都检不出，
//     清掉“整行是墨”的弦线行后的第二视图应补出两条（原视图没有滑线时才启用，避免误检）；
//   - cell22 的粗横梁原视图没有斜线；原视图已检出右侧 `\` 时不得启用第二视图，
//     否则横梁边缘会被误认成 intoFromAbove。
#include <filesystem>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../tab/tab_digits.hpp"
#include "../../tab/tab_slides.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail;

namespace {

std::filesystem::path fixture_dir() {
    return std::filesystem::path(__FILE__).parent_path().parent_path() / "fixtures";
}

common::Image load_fixture(const char* name) {
    auto decoded = common::decode_image(fixture_dir() / name);
    REQUIRE(decoded.ok());
    return decoded.take();
}

// screenshot_070_q70 cell 11：tab_box = [2083,1504,2659,1667]；
// 系统 tab 线 [1539,1569,1599,1629] → 裁片内相对 y。
std::vector<float> cell11_lines() {
    return {35.0f, 65.0f, 95.0f, 125.0f};
}

// cell 22：tab_box = [1810,3177,2659,3364]；系统 tab 线 [3236,3266,3296,3326]。
std::vector<float> cell22_lines() {
    return {59.0f, 89.0f, 119.0f, 149.0f};
}

std::vector<detail::TabSlide> slides_of(const common::Image& image, const std::vector<float>& lines,
                                        detail::TabScan* scan_out) {
    const measure::MeasureContext context{/*strings=*/4, /*time_beats=*/0, /*time_beat_type=*/0};
    const measure::ReadOptions options;
    *scan_out = detail::scan_tab_digits(image, lines, context, options);
    REQUIRE(scan_out->reason.empty());
    return detail::detect_tab_slides(image, lines, scan_out->blocks, scan_out->spacing,
                                     options.thresholds);
}

} // namespace

TEST_CASE("tab slide fallback: 跨弦线斜线在原视图漏检时由清弦线视图补出",
          "[measure][tab][slides]") {
    const common::Image image = load_fixture("old_man_cell11_screenshot.tab.png");
    detail::TabScan scan;
    const std::vector<detail::TabSlide> slides = slides_of(image, cell11_lines(), &scan);
    REQUIRE(scan.blocks.size() == 7);
    REQUIRE(slides.size() == 2);
    // 左侧 "/" 进入 A:12（blocks[0]）；右侧 "\" 离开 A:8（blocks[6]）。
    CHECK(slides[0].block_index == 0);
    CHECK(slides[0].side_left);
    CHECK(slides[0].up);
    CHECK(slides[1].block_index == 6);
    CHECK_FALSE(slides[1].side_left);
    CHECK_FALSE(slides[1].up);
}

TEST_CASE("tab slide fallback: 原视图已检出一条滑线时不启用第二视图（不误检横梁）",
          "[measure][tab][slides]") {
    const common::Image image = load_fixture("old_man_cell22.tab.png");
    detail::TabScan scan;
    const std::vector<detail::TabSlide> slides = slides_of(image, cell22_lines(), &scan);
    REQUIRE(scan.blocks.size() == 5);
    REQUIRE(slides.size() == 1);
    CHECK(slides.front().block_index == 4);
    CHECK_FALSE(slides.front().side_left);
    CHECK_FALSE(slides.front().up);
}
